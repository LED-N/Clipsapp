#include "capture/replay_engine.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QScreen>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <cstdio>
#include <windows.h>
namespace clipsapp {
std::shared_ptr<CaptureBackend> createPatternBackend(const RecordingProfile&, int);
}
using namespace clipsapp;

// Manual test only. Use the actual capture scheduler, D3D conversion, NVENC and
// replay buffer, with generated frames and audio. No screen or device input.
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return 2;
    QLabel window("  Clipsapp · test 144 FPS  ");
    window.setWindowTitle("Clipsapp · test");
    window.setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.setMinimumHeight(30);
    window.adjustSize();
    window.move(app.primaryScreen()->availableGeometry().topLeft() + QPoint(12, 12));
    QSystemTrayIcon icon(app.style()->standardIcon(QStyle::SP_ComputerIcon));
    icon.setToolTip(window.windowTitle());
    icon.show();
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    auto profile = AppConfig::defaults().profiles.first();
    auto& video = profile.video;
    video.targetId = "synthetic";
    video.width = 2560; video.height = 1440; video.fps = 144;
    video.encoder = "nvenc"; video.codec = "h264"; video.bitrateMbps = 100;
    video.effort = "fast"; video.rateControl = "bitrate";
    for (auto& source : profile.sources) source.enabled = true;
    auto capture = createPatternBackend(profile, 3);
    capture->setBuffering(true);
    std::atomic_bool stop{false};
    auto job = QtConcurrent::run([&] { return capture->run(stop, [](QString) {}); });
    const auto pump = [&](int ms) {
        QElapsedTimer clock; clock.start();
        while (!job.isFinished() && clock.elapsed() < ms) {
            app.processEvents();
            QThread::msleep(15);
        }
    };
    pump(2000);
    int status = 0;
    const QStringList modes = app.arguments().contains("--resume-minimized")
        ? QStringList{"minimized", "tray", "visible"}
        : QStringList{"visible", "tray", "minimized", "tray", "visible"};
    for (const QString& mode : modes) {
        if (mode == "tray") window.hide();
        else if (mode == "minimized") {
            window.showNormal();
            ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
        } else {
            window.showNormal();
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        }
        const auto state = mode == "visible" ? CaptureWindow::Visible :
                           mode == "tray" ? CaptureWindow::Tray : CaptureWindow::Minimized;
        capture->setWindowMode(state);
        pump(1300); // wait for the next one-second stats boundary
        const auto valid = [&] {
            return bool(IsWindowVisible(hwnd)) == (mode != "tray") &&
                (mode == "tray" || bool(IsIconic(hwnd)) == (mode == "minimized")) &&
                icon.isVisible() && !job.isFinished();
        };
        if (!valid()) {
            std::fprintf(stderr, "%s visible=%d iconic=%d tray=%d\n", qPrintable(mode),
                         int(IsWindowVisible(hwnd)), int(IsIconic(hwnd)), int(icon.isVisible()));
            status = 3; break;
        }
        const auto before = capture->pace();
        pump(10000);
        const auto after = capture->pace();
        const auto n = after.images - before.images;
        if (after.byWindow[int(state)].frames - before.byWindow[int(state)].frames != n) { status = 6; break; }
        if (!valid() || n <= 0 || !capture->stats().encoder.contains("nvenc")) { status = 4; break; }
        std::printf("%s frames=%lld lost=%lld repeated=%lld meanWakeUs=%.1f meanSendUs=%.1f\n",
            qPrintable(mode), n, after.lost - before.lost, after.repeated - before.repeated,
            double(after.sumUs[CapturePace::Wake] - before.sumUs[CapturePace::Wake]) / n,
            double(after.sendUs - before.sendUs) / n);
        std::fflush(stdout);
    }
    window.hide(); icon.hide();
    stop = true; job.waitForFinished();
    const auto total = capture->pace();
    std::printf("total=%lld lost=%lld repeated=%lld error=%s\n",total.images,total.lost,total.repeated,qPrintable(job.result()));
    return job.result().isEmpty() ? status : 5;
}
