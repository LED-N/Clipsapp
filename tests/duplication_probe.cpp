// A manual probe of the direct reading of a screen (DXGI Desktop Duplication): how many images it hands
// over for a screen that changes at every refresh, what one reading costs, and what the picture looks like.
// It shows a small animated window with four coloured corners, reads the screen it is on, and writes figures.
#include "platform/fine_wait.h"
#include "platform/windows_com.h"
#include "platform/windows_duplication.h"
#include "platform/windows_monitors.h"
#include "platform/windows_video.h"
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRasterWindow>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#include <d3d11.h>
using namespace clipsapp;
namespace {
class Moving final : public QRasterWindow {
public:
    Moving() { setFlags(Qt::Tool | Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint); resize(400, 240); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); ++m_step; painter.fillRect(QRect(0, 0, width(), height()), QColor::fromHsv(int(m_step * 7 % 360), 60, 90));
        painter.fillRect(0, 0, 60, 60, QColor(255, 0, 0)); painter.fillRect(width() - 60, 0, 60, 60, QColor(0, 255, 0));
        painter.fillRect(0, height() - 60, 60, 60, QColor(0, 0, 255)); painter.fillRect(width() - 60, height() - 60, 60, 60, QColor(255, 255, 0));
        painter.fillRect(int(80 + m_step * 5 % 220), 90, 20, 60, Qt::white);
    }
private:
    quint64 m_step = 0;
};
}
int main(int argc, char** argv) {
    QGuiApplication application(argc, argv);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"screen", "Which screen shows the animated window, by its rank", "rank", "0"});
    parser.addOption({"seconds", "How long to count", "seconds", "5"});
    parser.addOption({"cursor", "Draw the pointer into the images"});
    parser.addOption({"other-card", "Ask for the images on another device (WARP), as a laptop with two cards does"});
    parser.addOption({"rotation", "Treat the screen as turned by this DXGI_MODE_ROTATION (2, 3 or 4)", "value", "0"});
    parser.addOption({"borrow", "Ask for a screenshot from another thread while the screen is being read"});
    parser.addOption({"pointer-check", "Writes here the part of the screen around the pointer, as the clips show it. Leave the pointer still on a still part of the screen", "path"});
    parser.addOption({"screenshots", "Takes a screenshot of the first screen each way, shows no window, and compares them"});
    parser.addOption({"save", "Write the last image here", "path"}); parser.process(application);
    if (parser.isSet("screenshots")) {
        const auto target = monitorTargetId(windowsMonitors().first());
        // On a thread of their own while the main one keeps its message loop, as in the application: Windows answers through it.
        QString usualError, directError; QImage usual, direct; std::atomic_bool taken{false};
        std::thread taker([&] { usual = captureScreenImage(target, false, usualError); forceDesktopDuplication(true); direct = captureScreenImage(target, false, directError); taken = true; });
        QTimer waiting; QObject::connect(&waiting, &QTimer::timeout, &application, [&] { if (taken) application.quit(); }); waiting.start(20);
        application.exec(); taker.join();
        qint64 total = 0, count = 0;
        if (usual.size() == direct.size()) for (int y = 0; y < usual.height(); y += 8) for (int x = 0; x < usual.width(); x += 8) { const QRgb a = usual.pixel(x, y), b = direct.pixel(x, y); total += std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b)); ++count; }
        const QJsonObject shots{{"usualWidth", usual.width()}, {"usualHeight", usual.height()}, {"usualError", usualError}, {"directWidth", direct.width()}, {"directHeight", direct.height()}, {"directError", directError}, {"meanDifference", count ? double(total) / count / 3 : -1}};
        const auto json = QJsonDocument(shots).toJson(QJsonDocument::Indented); std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
        return usual.isNull() || direct.isNull() ? 1 : 0;
    }
    Moving window; const auto screens = QGuiApplication::screens();
    if (const int rank = parser.value("screen").toInt(); rank >= 0 && rank < screens.size()) { window.setScreen(screens[rank]); window.setPosition(screens[rank]->geometry().topLeft() + QPoint(120, 120)); }
    window.show();
    QTimer repaint; QObject::connect(&repaint, &QTimer::timeout, &window, [&window] { window.update(); }); repaint.setTimerType(Qt::PreciseTimer); repaint.start(2);
    const HMONITOR monitor = MonitorFromWindow(reinterpret_cast<HWND>(window.winId()), MONITOR_DEFAULTTOPRIMARY);
    const int seconds = std::clamp(parser.value("seconds").toInt(), 2, 60);
    QJsonObject report{{"seconds", seconds}, {"cursor", parser.isSet("cursor")}, {"otherCard", parser.isSet("other-card")}, {"rotation", parser.value("rotation").toInt()}};
    std::atomic_bool done{false}; QString error; QImage saved, borrowed; QString borrowError; int borrowMs = -1;
    std::thread reader([&] {
        try {
            Com<ID3D11Device> device; Com<ID3D11DeviceContext> context;
            check(D3D11CreateDevice(nullptr, parser.isSet("other-card") ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | (parser.isSet("other-card") ? 0 : D3D11_CREATE_DEVICE_VIDEO_SUPPORT), nullptr, 0, D3D11_SDK_VERSION, device.out(), nullptr, context.out()), "D3D11");
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            DesktopDuplication reading(device.p, monitor, parser.isSet("cursor"), parser.value("rotation").toInt());
            std::thread asker;
            std::vector<double> gaps, costs; int images = 0, waiting = 0; auto previous = std::chrono::steady_clock::time_point{};
            const auto started = std::chrono::steady_clock::now(), counted = started + std::chrono::seconds(1), end = counted + std::chrono::seconds(seconds);
            if (parser.isSet("borrow")) asker = std::thread([&] { std::this_thread::sleep_for(std::chrono::milliseconds(1500)); const auto asked = std::chrono::steady_clock::now(); borrowed = duplicatedScreenImage(monitor, parser.isSet("cursor"), borrowError); borrowMs = int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - asked).count()); });
            const FineWait pause(true);
            if (parser.isSet("pointer-check")) asker = std::thread([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(1200));
                CURSORINFO pointer{}; pointer.cbSize = sizeof(pointer); GetCursorInfo(&pointer);
                const QPoint spot = QPoint(pointer.ptScreenPos.x, pointer.ptScreenPos.y) - window.screen()->geometry().topLeft();
                QString failure; const QImage with = duplicatedScreenImage(monitor, true, failure), without = duplicatedScreenImage(monitor, false, failure);
                int under = 0; const auto differs = [&](int x, int y) { const QRgb a = with.pixel(x, y), b = without.pixel(x, y); return std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b)) > 48; };
                if (!with.isNull() && !without.isNull()) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) if (with.rect().contains(spot + QPoint(x, y))) under += differs(spot.x() + x, spot.y() + y);
                report.insert("pointerShowing", (pointer.flags & CURSOR_SHOWING) != 0); report.insert("pointerPixels", under); report.insert("pointerError", failure);
                if (!with.isNull()) with.copy(spot.x() - 16, spot.y() - 16, 64, 64).scaled(320, 320).save(parser.value("pointer-check"));
            });
            while (std::chrono::steady_clock::now() < end) {
                const auto before = std::chrono::steady_clock::now(); const auto step = reading.next(); const auto after = std::chrono::steady_clock::now();
                if (step == DesktopDuplication::Step::Waiting) ++waiting;
                if (step == DesktopDuplication::Step::Image && after >= counted) {
                    costs.push_back(std::chrono::duration<double, std::milli>(after - before).count());
                    if (previous != std::chrono::steady_clock::time_point{}) gaps.push_back(std::chrono::duration<double, std::milli>(after - previous).count());
                    previous = after; ++images;
                }
                pause.waitTicks(10000);
            }
            if (asker.joinable()) asker.join();
            std::sort(gaps.begin(), gaps.end()); std::sort(costs.begin(), costs.end());
            report.insert("images", images); report.insert("imagesPerSecond", images / double(seconds)); report.insert("waiting", waiting);
            if (!gaps.empty()) { report.insert("gapMedianMs", gaps[gaps.size() / 2]); report.insert("gapP99Ms", gaps[size_t(gaps.size() * 0.99)]); report.insert("gapMaxMs", gaps.back()); }
            if (!costs.empty()) { report.insert("costMedianMs", costs[costs.size() / 2]); report.insert("costP99Ms", costs[size_t(costs.size() * 0.99)]); }
            if (auto* picture = reading.image()) { D3D11_TEXTURE2D_DESC description; picture->GetDesc(&description); report.insert("width", int(description.Width)); report.insert("height", int(description.Height)); saved = textureImage(device.p, context.p, picture, QSize(int(description.Width), int(description.Height))); }
        } catch (const std::exception& failure) { error = QString::fromUtf8(failure.what()); }
        done = true;
    });
    QTimer poll; QObject::connect(&poll, &QTimer::timeout, &application, [&] { if (done) application.quit(); }); poll.start(50);
    application.exec(); reader.join();
    if (parser.isSet("save") && !saved.isNull()) report.insert("saved", saved.save(parser.value("save")));
    if (parser.isSet("borrow")) { report.insert("borrowedWidth", borrowed.width()); report.insert("borrowedMs", borrowMs); report.insert("borrowError", borrowError); }
    const QPoint corner = window.position() - window.screen()->geometry().topLeft(); report.insert("windowX", int(corner.x() * window.devicePixelRatio())); report.insert("windowY", int(corner.y() * window.devicePixelRatio())); report.insert("windowRatio", window.devicePixelRatio());
    report.insert("error", error);
    const auto json = QJsonDocument(report).toJson(QJsonDocument::Indented); std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
    return error.isEmpty() ? 0 : 1;
}
