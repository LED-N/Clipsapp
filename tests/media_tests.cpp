#include <QtTest>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QtConcurrent/QtConcurrentRun>
#include "capture/replay_engine.h"
#include "capture/history.h"
#include "platform/perf_meter.h"
#include "platform/windows_audio.h"
#include "platform/replay_disk.h"
#include "platform/windows_duplication.h"
#include <algorithm>
#include <stdexcept>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}
namespace clipsapp { std::shared_ptr<CaptureBackend> createSyntheticCaptureBackend(const RecordingProfile&); }
using namespace clipsapp;
struct Run {
    std::shared_ptr<CaptureBackend> backend;
    std::atomic_bool stop{false};
    QFuture<QString> future;
    explicit Run(const RecordingProfile& profile) : backend(createSyntheticCaptureBackend(profile)) {
        future = QtConcurrent::run([this] { return backend->run(stop, [](QString) {}); });
    }
    ~Run() { stop = true; future.waitForFinished(); }
};
class FailedStart final : public CaptureBackend {
public:
    explicit FailedStart(const RecordingProfile& profile) : m_backend(createSyntheticCaptureBackend(profile)) {}
    QString run(std::atomic_bool& stop, const std::function<void(QString)>&) override {
        return m_backend->run(stop, [](QString) { throw std::runtime_error("Erreur de capture simulée."); });
    }
    CaptureStats stats() const override { return m_backend->stats(); }
    ExportTask prepareSave(const QString& path) const override { return m_backend->prepareSave(path); }
private:
    std::shared_ptr<CaptureBackend> m_backend;
};
struct Inspection { QString error; int videoFrames = 0; QList<int> audioFrames, crossings; QList<double> peak; QStringList titles; double duration = 0; };
Inspection inspect(const QString& path) {
    Inspection result; AVFormatContext* format = nullptr;
    if (avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr) < 0) { result.error = "Cannot open clip"; return result; }
    avformat_find_stream_info(format, nullptr); result.duration = format->duration / double(AV_TIME_BASE);
    std::vector<AVCodecContext*> decoders(format->nb_streams, nullptr);
    result.audioFrames.fill(0, int(format->nb_streams));
    result.crossings.fill(0, int(format->nb_streams)); result.peak.fill(0, int(format->nb_streams)); QList<float> previous; previous.fill(0, int(format->nb_streams));
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const auto* codec = avcodec_find_decoder(format->streams[i]->codecpar->codec_id);
        decoders[i] = avcodec_alloc_context3(codec); avcodec_parameters_to_context(decoders[i], format->streams[i]->codecpar);
        if (avcodec_open2(decoders[i], codec, nullptr) < 0) result.error = "Cannot open decoder";
        const auto* title = av_dict_get(format->streams[i]->metadata, "handler_name", nullptr, 0); result.titles.append(title ? QString::fromUtf8(title->value) : QString());
    }
    auto* packet = av_packet_alloc(); auto* frame = av_frame_alloc();
    auto receive = [&](unsigned stream) {
        int code;
        while ((code = avcodec_receive_frame(decoders[stream], frame)) >= 0) {
            if (decoders[stream]->codec_type == AVMEDIA_TYPE_VIDEO) ++result.videoFrames;
            else {
                result.audioFrames[int(stream)] += frame->nb_samples;
                if (frame->format != AV_SAMPLE_FMT_FLTP) result.error = "Unexpected decoded audio format";
                else for (int sample = 0; sample < frame->nb_samples; ++sample) {
                    const float value = reinterpret_cast<float*>(frame->data[0])[sample];
                    result.peak[int(stream)] = std::max(result.peak[int(stream)], double(qAbs(value)));
                    if (previous[int(stream)] < 0 && value >= 0) ++result.crossings[int(stream)]; previous[int(stream)] = value;
                }
            }
            av_frame_unref(frame);
        }
        if (code != AVERROR(EAGAIN) && code != AVERROR_EOF) result.error = "Decoder rejected a frame";
    };
    while (av_read_frame(format, packet) >= 0) {
        const auto stream = unsigned(packet->stream_index);
        if (avcodec_send_packet(decoders[stream], packet) < 0) result.error = "Decoder rejected a packet";
        receive(stream); av_packet_unref(packet);
    }
    for (unsigned i = 0; i < decoders.size(); ++i) { avcodec_send_packet(decoders[i], nullptr); receive(i); avcodec_free_context(&decoders[i]); }
    av_frame_free(&frame); av_packet_free(&packet); avformat_close_input(&format); return result;
}
class MediaTests final : public QObject {
    Q_OBJECT
private slots:
    void onlyDefersCompressionWhenTheSameEncoderIsBusy() {
        auto load = [](int ours, int other) {
            return QJsonObject{{"videoEncodePct",QJsonArray{QJsonObject{{"total",ours+other},{"perf",ours}}}}};
        };
        QVERIFY(!History::sharedEncoderBusy(load(0,100),false));
        QVERIFY(!History::sharedEncoderBusy(load(96,0),false));
        QVERIFY(History::sharedEncoderBusy(load(60,35),false));
        QVERIFY(!History::sharedEncoderBusy(load(55,32),false));
        QVERIFY(History::sharedEncoderBusy(load(55,32),true));
        QVERIFY(!History::sharedEncoderBusy(load(52,30),true));
        QVERIFY(!History::sharedEncoderBusy({},true));
    }
    void attributesEncodingToClipsappDiscordAndOtherProcesses() {
        EncoderShare share;
        share.add(58.5,true,{});
        share.add(15,false,"Discord.exe"); share.add(10,false,"C:/Apps/DiscordPTB.EXE");
        share.add(4,false,"DiscordAudioHelper.exe"); share.add(1.5,false,{});
        auto row = share.json();
        QCOMPARE(row.value("perf").toDouble(),58.5);
        QCOMPARE(row.value("discord").toDouble(),25.);
        QCOMPARE(row.value("other").toDouble(),4.);
        QCOMPARE(row.value("unknown").toDouble(),1.5);
        QCOMPARE(row.value("total").toDouble(),89.);
    }
    void historySurvivesRestartAndRotatesOnlyItsOwnFiles() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto day = QDateTime::currentDateTimeUtc().date();
        auto fileFor = [&](int age) { return dir.filePath("perf-" + day.addDays(-age).toString(Qt::ISODate) + "-b.jsonl"); };
        for (auto path : {fileFor(7),fileFor(6),dir.filePath("notes.jsonl")}) {
            QFile old(path); QVERIFY(old.open(QIODevice::WriteOnly)); old.write("{\"previous\":true}\n");
        }
        {
            History history(dir.path());
            auto profile = AppConfig::defaults().profiles.first();
            profile.name = "private name"; profile.video.fps = 144;
            history.begin(profile,true,CaptureWindow::Visible);
            CapturePace pace;
            for (int i=0; i<10; ++i) {
                pace.add(144,20,100,300,40,0,false);
                pace.observeWindow(CaptureWindow::Visible,144,20,200,0,false);
                pace.observeInput(i ? 1 : 3, 2500);
            }
            history.sample({},pace,true);
            CapturePace tray;
            tray.add(144,0,0,9000,0,0,true);
            tray.queued = 1; tray.queueDrops = 1; tray.lost = 1; tray.queueUs = 8120; tray.queueLate = 1;
            tray.observeWindow(CaptureWindow::Tray,144,0,9000,1,true);
            tray.observeInput(0,-1);
            tray.retries = 1; tray.retryUs = 452; tray.retryLost = 1;
            pace.merge(tray);
            FrameIncident incident{2,1700000000000,1,1,100,10,40,12000,500,40};
            incident.precedingSendUs = 41600;
            incident.include({2,1700000000030,2,2,100,10,16000,20,500,40});
            QCOMPARE(incident.lost,3);
            QCOMPARE(incident.precedingSendUs,41600);
            QCOMPARE(incident.send,qint64(16000));
            incident.window = CaptureWindow::Tray;
            history.event("foreground_change");
            history.sample({},pace,true,true,false,{incident});
        }
        QVERIFY(!QFileInfo::exists(fileFor(7)));
        QVERIFY(QFileInfo::exists(fileFor(6)));
        QVERIFY(QFileInfo::exists(dir.filePath("notes.jsonl")));
        History next(dir.path());
        QSignalSpy spy(&next,&History::exported);
        next.exportTo(dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(),1,5000);
        QVERIFY(spy.first().at(1).toString().isEmpty());
        QFile saved(spy.first().at(0).toString()); QVERIFY(saved.open(QIODevice::ReadOnly));
        auto bytes = saved.readAll();
        QVERIFY(!bytes.contains("private name"));
        QCOMPARE(bytes.count("app_start"),2);
        QCOMPARE(bytes.count("app_stop"),1);
        QCOMPARE(bytes.count("foreground_change"),1);
        QVERIFY(bytes.contains("\"sendUs\":16000"));
        QVERIFY(bytes.contains("\"lostByDominantStage\""));
        QVERIFY(bytes.contains("\"freshFps\""));
        QCOMPARE(bytes.count("previous"),1);
        bool stopped = false;
        for (const auto& line : bytes.split('\n')) {
            if (line.isEmpty()) continue;
            auto entry = QJsonDocument::fromJson(line).object();
            QVERIFY(!entry.isEmpty());
            if (entry["event"] != "capture_stop") continue;
            stopped = true;
            QCOMPARE(entry["period"].toObject()["frames"].toInt(),1);
            QCOMPARE(entry["period"].toObject()["p99Us"].toInt(),9000);
            QCOMPARE(entry["total"].toObject()["frames"].toInt(),11);
            QCOMPARE(entry["total"].toObject()["lost"].toInt(),1);
            QCOMPARE(entry["total"].toObject()["repeated"].toInt(),1);
            const auto period = entry["period"].toObject(), total = entry["total"].toObject();
            QCOMPARE(total["windowsDelivered"].toInt(),12);
            QCOMPARE(total["batchReads"].toInt(),1);
            QCOMPARE(total["superseded"].toInt(),2);
            QCOMPARE(total["meanFrameAgeUs"].toInt(),2500);
            QVERIFY(!period.contains("meanFrameAgeUs"));
            QCOMPARE(period["emptyReads"].toInt(),1);
            QCOMPARE(period["batchReads"].toInt(),0);
            QCOMPARE(period["queueMeanUs"].toInt(),8120);
            QCOMPARE(period["queueLate"].toInt(),1);
            QCOMPARE(period["lostByDominantStage"].toObject()["queue"].toInt(),1);
            QCOMPARE(total["queueDrops"].toInt(),1);
            QCOMPARE(total["sourceMisses"].toInt(),0);
            QCOMPARE(period["retries"].toInt(),1);
            QCOMPARE(period["retryLost"].toInt(),1);
            QCOMPARE(total["meanRetryUs"].toInt(),452);
            QCOMPARE(total["byWindow"].toObject()["visible"].toObject()["frames"].toInt(),10);
            const auto modes = period["byWindow"].toObject();
            QCOMPARE(modes.size(),1);
            QCOMPARE(modes["tray"].toObject()["lost"].toInt(),1);
            QCOMPARE(modes["tray"].toObject()["slowSends"].toInt(),1);
            QCOMPARE(entry["incidents"].toArray().first().toObject()["window"].toString(), QString("tray"));
            QCOMPARE(entry["incidents"].toArray().first().toObject()["precedingSendUs"].toInt(),41600);
        }
        QVERIFY(stopped);
    }
    void samplesRealWindowsCountersWithoutCapturing() {
        PerfMeter meter;
        QTest::qWait(1100);
        const auto data = meter.sample();
        qInfo().noquote() << QJsonDocument(data).toJson(QJsonDocument::Compact);
        QVERIFY(data["intervalMs"].toInt() >= 900);
        QVERIFY(data["perfWorkingSetBytes"].toDouble() > 0);
        QVERIFY(data["perfPrivateBytes"].toDouble() > 0);
        QVERIFY(data["perfCpuPct"].isDouble());
        QVERIFY(data["perfWrittenBytes"].isDouble());
        QVERIFY(data["gpuCounters"].isBool());
    }
    void capturesAndExportsOneFullIntervalInTheBackground() {
        QTemporaryDir directory;
        auto profile = AppConfig::defaults().profiles.first();
        profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30;
        profile.video.targetId = "synthetic"; profile.detectGame = false;
        profile.replay.durationSeconds = 2;
        ReplayEngine engine(nullptr,createSyntheticCaptureBackend);
        engine.enableHistory(directory.filePath("performance"));
        QSignalSpy ticks(engine.history(), &History::tick);
        QSignalSpy exported(engine.history(), &History::exported);
        QSignalSpy saved(&engine, &ReplayEngine::saved);
        QString error;
        QVERIFY2(engine.start(profile,directory.path(),error),qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!ticks.isEmpty(),13000);
        engine.setWindowMode(CaptureWindow::Tray);
        engine.setWindowMode(CaptureWindow::Tray);
        QTest::qWait(250);
        QVERIFY2(engine.save(error),qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(),1,3000);
        engine.stop();
        QTRY_COMPARE_WITH_TIMEOUT(engine.state(),ReplayEngine::State::Idle,4000);
        engine.history()->exportTo(directory.path());
        QTRY_COMPARE_WITH_TIMEOUT(exported.size(),1,4000);
        QFile report(exported.first().first().toString());
        QVERIFY(report.open(QIODevice::ReadOnly));
        QSet<QString> events;
        for (auto line : report.readAll().split('\n')) {
            if (line.isEmpty()) continue;
            auto row = QJsonDocument::fromJson(line).object();
            auto kind = row.value("event").toString();
            events.insert(kind);
            if (kind == "app_start") continue;
            QCOMPARE(row["session"].toInt(),1);
            if (kind == "sample") {
                QVERIFY(row["load"].toObject()["intervalMs"].toInt() > 8000);
                QVERIFY(row["period"].toObject()["frames"].toInt() > 0);
                QVERIFY(row["bufferBytes"].toDouble() > 0);
                QVERIFY(row["period"].toObject().contains("receiveUs"));
                QVERIFY(row["period"].toObject().contains("windowsDelivered"));
            }
            if (kind == "replay_mp4") QVERIFY(row["opened"].toBool());
            if (kind == "window_change") QCOMPARE(row["window"].toString(), QString("tray"));
            if (kind == "capture_stop")
                QVERIFY(row["total"].toObject()["byWindow"].toObject()["tray"].toObject()["frames"].toInt() > 0);
        }
        for (auto kind : {"app_start","capture_start","capture_ready","sample","window_change","replay_mp4","capture_stop"})
            QVERIFY2(events.contains(kind),kind);
    }
    void replayQueueRefusesOversizePacketsWithoutBlocking() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        ReplayDisk disk(directory.path(), 8);
        EncodedPacket item;
        QVERIFY_EXCEPTION_THROWN(disk.store(item, QByteArray(9, 'a')), std::runtime_error);
        QVERIFY(!item.file);
        EncodedPacket next;
        disk.store(next, QByteArray("next")); QCOMPARE(next.payload(), QByteArray("next"));
    }
    void recordingSurvivesAReplayWriteFailure() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto profile = AppConfig::defaults().profiles.first();
        profile.video.width = 320; profile.video.height = 192; profile.video.fps = 60; profile.video.bitrateMbps = 5;
        profile.replay.storage = "disk";
        profile.replay.diskFolder = directory.filePath("buffer");
        profile.replay.diskLimitMiB = 1024;
        auto backend = createSyntheticCaptureBackend(profile);
        backend->setBuffering(false);
        std::atomic_bool stop{false};
        const auto path = directory.filePath("survives.mp4");
        auto future = QtConcurrent::run([&] {
            return backend->run(stop, [&](QString) {
                const auto error = backend->startRecording(path);
                if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
            });
        });
        auto cleanup = qScopeGuard([&] { stop = true; future.waitForFinished(); });
        QTRY_VERIFY_WITH_TIMEOUT(backend->stats().recordingSeconds > 0.1, 5000);
        { QFile block(profile.replay.diskFolder); QVERIFY(block.open(QIODevice::NewOnly | QIODevice::WriteOnly)); }
        backend->setBuffering(true);
        QTRY_VERIFY_WITH_TIMEOUT(!backend->stats().bufferError.isEmpty(), 3000);
        QVERIFY(backend->stats().recording);
        QTRY_VERIFY_WITH_TIMEOUT(backend->stats().recordingSeconds > 1, 4000);
        stop = true; future.waitForFinished();
        QVERIFY2(future.result().isEmpty(), qPrintable(future.result()));
        const auto recording = backend->takeRecording();
        QVERIFY(recording.kept);
        QVERIFY(recording.frames > 0);
        {
            History history(directory.path());
            history.file("recording_mp4",path,recording.seconds,recording.frames);
        }
        QFile report(directory.filePath(QDir(directory.path()).entryList({"perf-*.jsonl"}).value(0)));
        QVERIFY(report.open(QIODevice::ReadOnly));
        const auto summary = report.readAll();
        QVERIFY(summary.contains("\"opened\":true"));
        QVERIFY(summary.contains("writerFps"));
        const auto saved = inspect(path);
        QVERIFY(saved.error.isEmpty()); QVERIFY(saved.duration >= 1);
        QVERIFY(qAbs(saved.duration - saved.audioFrames[1] / 48000.0) < 0.055);
    }
    void cutsAWindowOutOfTheScreenItIsOn() {
        const QRect screen(1920, 0, 2560, 1440);
        QCOMPARE(windowOnScreen(QRect(2000, 100, 800, 600), screen), QRect(80, 100, 800, 600));
        QCOMPARE(windowOnScreen(QRect(1800, -20, 400, 300), screen), QRect(0, 0, 280, 280));
        QVERIFY(windowOnScreen(QRect(0, 0, 800, 600), screen).isEmpty());
    }
    void savesDecodableVideoAndThreeNamedAudioTracksWithoutStopping() {
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5; profile.replay.durationSeconds = 2;
        for (auto& source : profile.sources) source.enabled = true;
        Run capture(profile); QTemporaryDir directory; QVERIFY(directory.isValid());
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames >= 150 || capture.future.isFinished(), 10000);
        QVERIFY2(!capture.future.isFinished(), qPrintable(capture.future.isFinished() ? capture.future.result() : QString()));
        const auto before = capture.backend->stats().videoFrames;
        const auto path = directory.filePath(QStringLiteral("Clip avec espaces et été.mp4"));
        const auto saved = capture.backend->save(path); QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        const auto inspected = inspect(path); QVERIFY2(inspected.error.isEmpty(), qPrintable(inspected.error));
        QCOMPARE(inspected.titles, QStringList({QStringLiteral("Vidéo"), "Micro", "Jeu", "Discord"}));
        QVERIFY(inspected.videoFrames >= 50); QVERIFY(inspected.duration >= 2.0 && inspected.duration <= 4.2);
        for (int stream = 1; stream < 4; ++stream) {
            QVERIFY(inspected.audioFrames[stream] > 48000); QVERIFY(inspected.peak[stream] > 0.05);
            QVERIFY(qAbs(inspected.audioFrames[stream] / 48000.0 - inspected.duration) < 0.075);
            const double frequency = inspected.crossings[stream] * 48000.0 / inspected.audioFrames[stream]; QVERIFY(qAbs(frequency - (220 + stream * 110)) < 10);
        }
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames > before + 10, 2000);
        const auto duplicate = capture.backend->save(path); QVERIFY(!duplicate.error.isEmpty()); QVERIFY(QFile::exists(path));
        // Prepare a requested export, then stop before executing it. It must use
        // its own snapshot even though the capture buffer has been released.
        const auto pending = capture.backend->prepareSave(directory.filePath("requested-before-stop.mp4"));
        capture.stop = true; capture.future.waitForFinished(); QVERIFY2(capture.future.result().isEmpty(), qPrintable(capture.future.result()));
        QCOMPARE(capture.backend->stats().bytes, qint64(0)); QCOMPARE(capture.backend->stats().seconds, 0.0);
        QCOMPARE(capture.backend->stats().videoFrames, quint64(0)); QVERIFY(capture.backend->stats().encoder.isEmpty());
        const auto afterStop = capture.backend->save(directory.filePath("after-stop.mp4")); QVERIFY(!afterStop.error.isEmpty());
        QVERIFY(!QFile::exists(afterStop.path)); QVERIFY(QFile::exists(path));
        const auto requested = pending(); QVERIFY2(requested.error.isEmpty(), qPrintable(requested.error));
        QVERIFY(inspect(requested.path).error.isEmpty());
    }
    void aReplayKeptOnDiskSavesTheSameClipAndLeavesNoFileBehind() {
        QTemporaryDir directory; QVERIFY(directory.isValid()); const auto folder = directory.filePath(QStringLiteral("Buffer du replay"));
        // A file left by a replay stopped by a power cut goes at the next start.
        QVERIFY(QDir().mkpath(folder)); { QFile left(QDir(folder).filePath("clipsapp-replay-1-1.tmp")); QVERIFY(left.open(QIODevice::WriteOnly)); left.write("old"); }
        const auto files = [&] { return QDir(folder).entryList({QStringLiteral("clipsapp-replay-*.tmp")}, QDir::Files); };
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5; profile.replay.durationSeconds = 2;
        profile.replay.storage = "disk"; profile.replay.diskFolder = folder; profile.replay.diskLimitMiB = 1024;
        Run capture(profile);
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames >= 120 || capture.future.isFinished(), 10000);
        QVERIFY2(!capture.future.isFinished(), qPrintable(capture.future.isFinished() ? capture.future.result() : QString()));
        QCOMPARE(files().size(), 1); QVERIFY(!files().contains("clipsapp-replay-1-1.tmp")); QVERIFY(capture.backend->stats().bytes > 0);
        const auto saved = capture.backend->save(directory.filePath("disk.mp4")); QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        const auto inspected = inspect(saved.path); QVERIFY2(inspected.error.isEmpty(), qPrintable(inspected.error));
        QVERIFY(inspected.videoFrames >= 50); QVERIFY(inspected.duration >= 2.0 && inspected.duration <= 4.2); QVERIFY(inspected.audioFrames[1] > 48000);
        // A clip asked for just before the stop is still written from the disk; then nothing is left.
        auto pending = capture.backend->prepareSave(directory.filePath("before-stop.mp4"));
        capture.stop = true; capture.future.waitForFinished(); QVERIFY2(capture.future.result().isEmpty(), qPrintable(capture.future.result()));
        const auto requested = pending(); QVERIFY2(requested.error.isEmpty(), qPrintable(requested.error)); QVERIFY(inspect(requested.path).error.isEmpty());
        pending = {}; QVERIFY(files().isEmpty());
    }
    void aRecordingOutlastsTheReplayStaysReadableWhileWrittenAndEndsComplete() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5; profile.replay.durationSeconds = 2;
        for (auto& source : profile.sources) source.enabled = true;
        Run capture(profile);
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames >= 90 || capture.future.isFinished(), 10000);
        QVERIFY2(!capture.future.isFinished(), qPrintable(capture.future.isFinished() ? capture.future.result() : QString()));
        const auto path = directory.filePath(QStringLiteral("Jeu-Enregistrement été.mp4"));
        const auto existing = directory.filePath("existing.mp4");
        { QFile witness(existing); QVERIFY(witness.open(QIODevice::NewOnly | QIODevice::WriteOnly)); witness.write("do not remove"); }
        QVERIFY(!capture.backend->startRecording(existing).isEmpty());
        { QFile witness(existing); QVERIFY(witness.open(QIODevice::ReadOnly)); QCOMPARE(witness.readAll(), QByteArray("do not remove")); }
        const auto started = capture.backend->startRecording(path); QVERIFY2(started.isEmpty(), qPrintable(started));
        QVERIFY(!capture.backend->startRecording(directory.filePath("second.mp4")).isEmpty()); QVERIFY(!QFile::exists(directory.filePath("second.mp4")));
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().recordingSeconds >= 3.5, 10000); QVERIFY(capture.backend->stats().recording); QVERIFY(capture.backend->stats().recordingBytes > 0);
        // Being written, it is already readable up to its last fragment: a crash would leave that much.
        const auto copy = directory.filePath("copy-while-recording.mp4"); QVERIFY(QFile::copy(path, copy));
        const auto partial = inspect(copy); QVERIFY(partial.videoFrames >= 30);
        // Clips are still saved meanwhile, from the replay.
        const auto clip = capture.backend->save(directory.filePath("clip.mp4")); QVERIFY2(clip.error.isEmpty(), qPrintable(clip.error));
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().recordingSeconds >= 5, 10000);
        // A result is given once: it is taken in a loop of its own, not by a check that asks twice.
        capture.backend->stopRecording(); RecordingResult result;
        for (int wait = 0; wait < 200 && result.path.isEmpty(); ++wait) { QTest::qWait(50); result = capture.backend->takeRecording(); }
        QCOMPARE(result.path, path); QVERIFY(result.kept); QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(!capture.backend->stats().recording);
        // Longer than the replay keeps, with the picture and the three named tracks.
        const auto inspected = inspect(path); QVERIFY2(inspected.error.isEmpty(), qPrintable(inspected.error));
        QCOMPARE(inspected.titles, QStringList({QStringLiteral("Vidéo"), "Micro", "Jeu", "Discord"}));
        QVERIFY2(inspected.duration >= 5 && inspected.duration <= 9, qPrintable(QString::number(inspected.duration))); QVERIFY(inspected.videoFrames >= 5 * 30 - 5);
        for (int stream = 1; stream < 4; ++stream) QVERIFY(qAbs(inspected.audioFrames[stream] / 48000.0 - inspected.duration) < 0.075);
        // A recording stopped by the end of the capture is completed before the capture ends.
        const auto second = directory.filePath("ended-with-capture.mp4"); QVERIFY(capture.backend->startRecording(second).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().recordingSeconds >= 2, 10000);
        capture.stop = true; capture.future.waitForFinished(); QVERIFY2(capture.future.result().isEmpty(), qPrintable(capture.future.result()));
        result = capture.backend->takeRecording(); QCOMPARE(result.path, second); QVERIFY(result.kept); QVERIFY(inspect(second).error.isEmpty());
    }
    void aRecordingAloneKeepsNoReplayAndTheReplayComesAndGoesBesideIt() {
        QTemporaryDir directory; ReplayEngine engine(nullptr, createSyntheticCaptureBackend);
        auto profile = AppConfig::defaults().profiles.first(); profile.gameName = "ARC Raiders";
        profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5; profile.video.targetId = "synthetic";
        QSignalSpy started(&engine, &ReplayEngine::recordingStarted), recorded(&engine, &ReplayEngine::recorded);
        // Started for a recording, the capture keeps no replay: nothing to save, nothing in memory.
        QString error; QVERIFY2(engine.start(profile, directory.path(), error, ReplayEngine::Purpose::Recording), qPrintable(error)); QVERIFY(engine.recording()); QVERIFY(!engine.replaying());
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 10000); QCOMPARE(engine.state(), ReplayEngine::State::Running);
        const auto path = started.first().first().toString(); QVERIFY(path.contains(QStringLiteral("ARC Raiders-Enregistrement-"))); QCOMPARE(QFileInfo(path).dir().dirName(), QStringLiteral("ARC Raiders"));
        QTRY_VERIFY_WITH_TIMEOUT(engine.stats().recordingSeconds >= 2, 10000);
        QCOMPARE(engine.stats().seconds, 0.0); QCOMPARE(engine.stats().bytes, qint64(0)); QVERIFY(!engine.save(error));
        // The replay joins it, then leaves again: the recording goes on, and the replay lets its memory go.
        engine.startReplay(); QVERIFY(engine.replaying()); QTRY_VERIFY_WITH_TIMEOUT(engine.stats().seconds >= 1, 10000);
        engine.stopReplay(); QVERIFY(!engine.replaying()); QCOMPARE(engine.state(), ReplayEngine::State::Running); QVERIFY(engine.recording());
        QTRY_COMPARE_WITH_TIMEOUT(engine.stats().bytes, qint64(0), 2000); QVERIFY(engine.stats().recordingSeconds >= 3);
        // Without a replay, the capture ends with the recording.
        engine.stopRecording();
        QTRY_COMPARE_WITH_TIMEOUT(recorded.count(), 1, 10000); QVERIFY(recorded.first().at(2).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(engine.state(), ReplayEngine::State::Idle, 10000); QVERIFY(!engine.recording()); QVERIFY(inspect(path).error.isEmpty());
        // The replay goes on after a recording made beside it; stopping the replay during a recording leaves the recording.
        QVERIFY2(engine.start(profile, directory.path(), error), qPrintable(error)); QTRY_COMPARE_WITH_TIMEOUT(engine.state(), ReplayEngine::State::Running, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(engine.stats().seconds > 0, 10000); QTest::qWait(1100);
        QVERIFY2(engine.startRecording(error), qPrintable(error)); QTRY_VERIFY_WITH_TIMEOUT(engine.stats().recordingSeconds >= 1, 10000);
        engine.stopRecording(); QTRY_COMPARE_WITH_TIMEOUT(recorded.count(), 2, 10000); QTest::qWait(700); QCOMPARE(engine.state(), ReplayEngine::State::Running); QVERIFY(engine.replaying());
        QVERIFY2(engine.startRecording(error), qPrintable(error)); engine.stopReplay(); QTest::qWait(700); QCOMPARE(engine.state(), ReplayEngine::State::Running); QVERIFY(engine.recording());
        engine.stopRecording(); QTRY_COMPARE_WITH_TIMEOUT(recorded.count(), 3, 10000); QTRY_COMPARE_WITH_TIMEOUT(engine.state(), ReplayEngine::State::Idle, 10000);
    }
    void aReplayOnDiskSaysWhyItCannotStart() {
        // A file stands where the folder should be: the replay stops at once and names the folder.
        QTemporaryDir directory; { QFile occupied(directory.filePath("occupé")); QVERIFY(occupied.open(QIODevice::WriteOnly)); }
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 30; profile.video.bitrateMbps = 5;
        profile.replay.storage = "disk"; profile.replay.diskFolder = directory.filePath("occupé/Buffer du replay");
        Run capture(profile); capture.future.waitForFinished();
        const auto error = capture.future.result(); QVERIFY2(error.contains(QStringLiteral("Buffer du replay")), qPrintable(error)); QCOMPARE(capture.backend->stats().videoFrames, quint64(0));
    }
    void recordsAt144ImagesPerSecondWithPictureAndSoundInStep() {
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 144; profile.video.bitrateMbps = 5; profile.replay.durationSeconds = 2;
        Run capture(profile); QTemporaryDir directory;
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames >= 3 * 144 || capture.future.isFinished(), 10000);
        QVERIFY2(!capture.future.isFinished(), qPrintable(capture.future.isFinished() ? capture.future.result() : QString()));
        const auto stats = capture.backend->stats();
        QVERIFY(stats.effectiveFps > 0 && stats.effectiveFps <= 144);
        const auto saved = capture.backend->save(directory.filePath("fast.mp4")); QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        {
            History history(directory.path());
            history.file("replay_mp4",saved.path,saved.seconds);
        }
        QFile report(directory.filePath(QDir(directory.path()).entryList({"perf-*.jsonl"}).value(0)));
        QVERIFY(report.open(QIODevice::ReadOnly));
        const auto summary = report.readAll();
        QVERIFY(summary.contains("headerFrames"));
        QVERIFY(summary.contains("\"fps\":"));
        QVERIFY(summary.contains("\"type\":\"audio\""));
        QVERIFY(!summary.contains("fast.mp4"));
        const auto inspected = inspect(saved.path); QVERIFY2(inspected.error.isEmpty(), qPrintable(inspected.error));
        // Whatever the encoder had time for, the clip lasts what was recorded: an image given up is not time slowed down.
        QVERIFY(inspected.duration >= 2.0 && inspected.duration <= 4.2); QVERIFY(inspected.videoFrames >= 144); QVERIFY(inspected.videoFrames <= int(inspected.duration * 144) + 2);
        QVERIFY(qAbs(inspected.audioFrames[1] / 48000.0 - inspected.duration) < 0.075);
    }
    void groupsSourcesOnOneTrackAndOmitsDisabledSources() {
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.fps = 60; profile.video.bitrateMbps = 5;
        profile.sources[0].enabled = false; profile.sources[1].enabled = profile.sources[2].enabled = true; profile.sources[2].trackId = profile.sources[1].trackId;
        Run capture(profile); QTemporaryDir directory;
        QTRY_VERIFY_WITH_TIMEOUT(capture.backend->stats().videoFrames >= 90 || capture.future.isFinished(), 8000);
        QVERIFY2(!capture.future.isFinished(), qPrintable(capture.future.isFinished() ? capture.future.result() : QString()));
        const auto saved = capture.backend->save(directory.filePath("grouped.mp4")); QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        const auto inspected = inspect(saved.path); QCOMPARE(inspected.titles, QStringList({QStringLiteral("Vidéo"), "Jeu"})); QVERIFY2(inspected.error.isEmpty(), qPrintable(inspected.error));
    }
    void engineClearsOnStopFinishesRequestedExportAndRestartsEmpty() {
        auto profile = AppConfig::defaults().profiles.first();
        profile.gameName = "ARC Raiders";
        profile.video.width = 320; profile.video.height = 192; profile.video.fps = 60; profile.video.bitrateMbps = 5; profile.video.targetId = "synthetic";
        QTemporaryDir directory; ReplayEngine engine(nullptr, createSyntheticCaptureBackend);
        QSignalSpy saved(&engine, &ReplayEngine::saved), failed(&engine, &ReplayEngine::failed);
        QString error;
        QVERIFY(!engine.save(error));
        QVERIFY2(engine.start(profile, directory.path(), error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(engine.state() == ReplayEngine::State::Running && engine.stats().videoFrames >= 30, 5000);
        QVERIFY(engine.stats().bytes > 0);
        QVERIFY2(engine.save(error), qPrintable(error));
        engine.stop(); QCOMPARE(engine.state(), ReplayEngine::State::Stopping);
        QVERIFY(!engine.save(error));
        QTRY_COMPARE_WITH_TIMEOUT(engine.state(), ReplayEngine::State::Idle, 5000);
        QCOMPARE(engine.stats().bytes, qint64(0)); QCOMPARE(engine.stats().seconds, 0.0);
        QVERIFY(!engine.save(error));
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000); QCOMPARE(failed.size(), 0);
        const auto path = saved.first().first().toString(); QVERIFY(QFile::exists(path)); QVERIFY(inspect(path).error.isEmpty());
        QVERIFY(QFileInfo(path).fileName().startsWith("ARC Raiders-")); QCOMPARE(QFileInfo(path).dir().dirName(), QString("ARC Raiders"));
        QVERIFY2(engine.start(profile, directory.path(), error), qPrintable(error));
        QCOMPARE(engine.state(), ReplayEngine::State::Starting);
        QTRY_VERIFY_WITH_TIMEOUT(engine.state() == ReplayEngine::State::Running && engine.stats().videoFrames >= 10, 5000);
        QVERIFY(engine.stats().seconds < 0.5);
        engine.stop(); QTRY_COMPARE_WITH_TIMEOUT(engine.state(), ReplayEngine::State::Idle, 5000);
        QCOMPARE(engine.stats().bytes, qint64(0)); QCOMPARE(saved.size(), 1);
    }
    void engineClearsWhenStartupIsCancelledOrFails() {
        auto profile = AppConfig::defaults().profiles.first(); profile.video.width = 320; profile.video.height = 192; profile.video.targetId = "synthetic";
        QTemporaryDir directory; QString error;
        ReplayEngine cancelled(nullptr, createSyntheticCaptureBackend);
        QVERIFY2(cancelled.start(profile, directory.path(), error), qPrintable(error)); cancelled.stop();
        QTRY_COMPARE_WITH_TIMEOUT(cancelled.state(), ReplayEngine::State::Idle, 5000);
        QCOMPARE(cancelled.stats().bytes, qint64(0)); QCOMPARE(cancelled.stats().seconds, 0.0); QVERIFY(!cancelled.save(error));
        std::shared_ptr<CaptureBackend> backend;
        ReplayEngine broken(nullptr, [&](const RecordingProfile& config) { backend = std::make_shared<FailedStart>(config); return backend; });
        QSignalSpy failed(&broken, &ReplayEngine::failed);
        QVERIFY2(broken.start(profile, directory.path(), error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(broken.state(), ReplayEngine::State::Error, 5000);
        QCOMPARE(failed.size(), 1); QCOMPARE(broken.stats().bytes, qint64(0)); QCOMPARE(broken.stats().seconds, 0.0);
        QVERIFY(!broken.save(error));
        QCOMPARE(backend->stats().bytes, qint64(0)); QVERIFY(backend->stats().encoder.isEmpty());
        const auto rejected = backend->save(directory.filePath("after-error.mp4")); QVERIFY(!rejected.error.isEmpty()); QVERIFY(!QFile::exists(rejected.path));
    }
    void anAbsentMicrophoneSilencesItsTrackWithoutStoppingAnything() {
        // A device that does not exist is what an unplugged one looks like: nothing is opened, nothing is heard.
        AudioSource source; source.id = "absent"; source.name = "Micro USB"; source.kind = SourceKind::Microphone; source.targetId = "{0.0.1.00000000}.{00000000-0000-0000-0000-00000000c11a}";
        WindowsAudio audio(source); audio.start(windowsClock100ns());
        QVERIFY(audio.error().isEmpty()); QTRY_VERIFY_WITH_TIMEOUT(!audio.unavailable().isEmpty(), 2000); QCOMPARE(audio.source().name, QString("Micro USB"));
        std::vector<float> left(1024, 0.0f), right(1024, 0.0f); audio.mix(0, 1024, left.data(), right.data());
        QVERIFY(std::all_of(left.begin(), left.end(), [](float sample) { return sample == 0.0f; }));
        // Tried again every second, it stays missing without ever becoming an error.
        QTest::qWait(1300); QVERIFY(audio.error().isEmpty()); QVERIFY(!audio.unavailable().isEmpty());
    }
};
QTEST_GUILESS_MAIN(MediaTests)
#include "media_tests.moc"
