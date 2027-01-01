#include "capture/replay_engine.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <cstdio>
namespace clipsapp {
std::shared_ptr<CaptureBackend> createPatternBackend(const RecordingProfile&, int);
}
using namespace clipsapp;
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc != 3 && argc != 4) return 2;
    const auto path = QDir::current().absoluteFilePath(app.arguments().at(2));
    auto profile = AppConfig::defaults().profiles.first();
    auto& video = profile.video;
    video.width = 2560; video.height = 1440; video.fps = 144; video.bitrateMbps = 100;
    video.encoder = "nvenc"; video.targetId = "synthetic";
    if (qEnvironmentVariableIsSet("CLIPSAPP_PERF_PROBE_60")) {
        video.fps = 60; video.preset = "high"; applyQualityPreset(video);
    }
    video.effort = "fast";
    if (qEnvironmentVariableIsSet("CLIPSAPP_PERF_PROBE_120")) video.targetId = "synthetic120";
    for (auto& source : profile.sources) source.enabled = true;
    auto backend = createPatternBackend(profile, app.arguments().at(1).toInt());
    backend->setBuffering(argc == 4);
    std::atomic_bool stop{false};
    QElapsedTimer timer; timer.start();
    auto future = QtConcurrent::run([&] {
        return backend->run(stop, [&](QString) {
            const auto error = backend->startRecording(path);
            if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
        });
    });
    while (!future.isFinished() && !backend->stats().videoFrames && timer.elapsed() < 5000) QThread::msleep(5);
    timer.restart();
    while (!future.isFinished() && timer.elapsed() < 3000) QThread::msleep(5);
    ExportResult replay;
    if (argc == 4 && !future.isFinished()) replay = backend->save(QDir::current().absoluteFilePath(app.arguments().at(3)));
    stop = true; future.waitForFinished();
    if (argc == 4 && (!replay.error.isEmpty() || replay.seconds <= 0)) {
        std::fprintf(stderr, "%s\n", qUtf8Printable(replay.error)); return 3;
    }
    const auto result = backend->takeRecording();
    const auto pace = backend->pace();
    std::printf("fps=%d mbps=%d frames=%lld lost=%lld queued=%lld drops=%lld sourceMisses=%lld late=%lld meanQueueUs=%.1f sendUs=%.1f\n",
        video.fps,video.bitrateMbps,pace.images,pace.lost,pace.queued,pace.queueDrops,pace.sourceMisses,pace.queueLate,
        double(pace.queueUs)/std::max<qint64>(1,pace.queued),double(pace.sendUs)/std::max<qint64>(1,pace.images));
    if (pace.queued && (pace.queued != pace.images || pace.lost != pace.queueDrops + pace.sourceMisses)) return 5;
    if (video.targetId == "synthetic120" &&
        (!pace.repeated || pace.delivered != pace.images - pace.repeated)) return 4;
    const auto report = backend->report();
    std::printf("%s\n%s\n%s\n", qUtf8Printable(future.result()), qUtf8Printable(result.error), qUtf8Printable(report.lines.join('\n')));
    return future.result().isEmpty() && result.error.isEmpty() && result.kept ? 0 : 1;
}
