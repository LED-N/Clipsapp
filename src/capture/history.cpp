#include "history.h"
#include "core/i18n.h"
#include "frame_retry.h"
#include "core/app_log.h"
#include "platform/perf_meter.h"
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QUuid>
#include <QCoreApplication>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
extern "C" {
#include <libavformat/avformat.h>
}

namespace clipsapp {
namespace {
QString uniqueId() { return QUuid::createUuid().toString(QUuid::Id128).left(12); }
QString timestamp() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
double rounded(double value) { return std::round(value * 1000.) / 1000.; }
QJsonObject timings(const CapturePace& now, const CapturePace& before, int fps) {
    CapturePace diff;
    diff.images = now.images - before.images;
    diff.repeated = now.repeated - before.repeated;
    diff.lost = now.lost - before.lost;
    QJsonObject result{{"frames",diff.images},{"lost",diff.lost},{"repeated",diff.repeated}};
    if (diff.images <= 0) return result;
    for (int i = 0; i < CapturePace::bins; ++i) diff.histogram[i] = now.histogram[i] - before.histogram[i];
    result["fps"] = rounded(diff.fps(fps));
    result["freshFps"] = rounded(diff.freshFps(fps));
    result["windowsDelivered"] = now.delivered - before.delivered;
    result["emptyReads"] = now.emptyReads - before.emptyReads;
    result["batchReads"] = now.batchReads - before.batchReads;
    result["superseded"] = now.superseded - before.superseded;
    const auto queued = now.queued - before.queued;
    if (queued > 0) {
        result["queued"] = queued;
        result["queueDrops"] = now.queueDrops - before.queueDrops;
        result["sourceMisses"] = now.sourceMisses - before.sourceMisses;
        result["queueLate"] = now.queueLate - before.queueLate;
        result["queueMeanUs"] = rounded(double(now.queueUs - before.queueUs) / queued);
    }
    if (now.retries > before.retries) {
        result["retries"] = now.retries - before.retries;
        result["recovered"] = now.recovered - before.recovered;
        result["retryLost"] = now.retryLost - before.retryLost;
        result["meanRetryUs"] = rounded(double(now.retryUs - before.retryUs) / (now.retries - before.retries));
    }
    const auto ages = now.ageSamples - before.ageSamples;
    if (ages > 0) {
        result["ageSamples"] = ages;
        result["meanFrameAgeUs"] = rounded(double(now.ageUs - before.ageUs) / ages);
    }
    QJsonObject windows;
    for (int i = 0; i < int(CaptureWindow::Count); ++i) {
        const auto& w = now.byWindow[i]; const auto& previous = before.byWindow[i];
        const auto count = w.frames - previous.frames;
        if (count <= 0) continue;
        windows[captureWindowName(CaptureWindow(i))] = QJsonObject{
            {"frames",count}, {"lost",w.lost - previous.lost}, {"repeated",w.repeated - previous.repeated},
            {"wakeUs",rounded(double(w.wakeUs - previous.wakeUs) / count)},
            {"sendUs",rounded(double(w.sendUs - previous.sendUs) / count)},
            {"slowSends",w.slowSends - previous.slowSends}};
    }
    if (!windows.isEmpty()) result["byWindow"] = windows;
    result["sendUs"] = rounded(double(now.sendUs - before.sendUs) / diff.images);
    result["receiveUs"] = rounded(double(now.receiveUs - before.receiveUs) / diff.images);
    result["p95Us"] = diff.percentileUs(95);
    result["p99Us"] = diff.percentileUs(99);
    const char* names[] = {"wake","read","encode","audio","output"};
    QJsonObject times, misses, dominant;
    for (int i = 0; i < CapturePace::StageCount; ++i) {
        times[names[i]] = rounded(double(now.sumUs[i] - before.sumUs[i]) / diff.images);
        misses[names[i]] = now.over[i] - before.over[i];
        if (now.missed[i] > before.missed[i]) dominant[names[i]] = now.missed[i] - before.missed[i];
    }
    result["meanUs"] = times;
    result["overBudget"] = misses;
    if (now.queueDrops > before.queueDrops) dominant["queue"] = now.queueDrops - before.queueDrops;
    if (now.sourceMisses > before.sourceMisses) dominant["capture"] = now.sourceMisses - before.sourceMisses;
    if (!dominant.isEmpty()) result["lostByDominantStage"] = dominant;
    return result;
}
// Only open our own completed local file. No decoding, packet scan or network.
QJsonObject inspectMp4(const QString& path, double expected, quint64 written) {
    QJsonObject result{{"expectedSec",expected},{"opened",false}};
    if (written) result["writtenFrames"] = qint64(written);
    if (!QFileInfo(path).isFile()) return result;
    result["bytes"] = QFileInfo(path).size();
    AVFormatContext* format = nullptr;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    const auto rc = avformat_open_input(&format, path.toUtf8().constData(), av_find_input_format("mov"), &options);
    av_dict_free(&options);
    if (rc < 0) return result;
    result["opened"] = true;
    QJsonArray tracks;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const auto* stream = format->streams[i];
        const auto* params = stream->codecpar;
        auto seconds = stream->duration > 0 ? stream->duration * av_q2d(stream->time_base) : 0.;
        QJsonObject track{{"codec",avcodec_get_name(params->codec_id)}};
        if (seconds > 0) track["seconds"] = rounded(seconds);
        if (stream->start_time != AV_NOPTS_VALUE) track["startSec"] = rounded(stream->start_time * av_q2d(stream->time_base));
        if (params->codec_type == AVMEDIA_TYPE_VIDEO) {
            track["type"] = "video"; track["width"] = params->width; track["height"] = params->height;
            // A fragmented recording may expose only the first fragment in
            // nb_frames. Keep its writer count separate from header metadata.
            if (stream->nb_frames > 0) track["headerFrames"] = qint64(stream->nb_frames);
            if (!written && stream->nb_frames > 0 && seconds > 0) track["fps"] = rounded(stream->nb_frames / seconds);
            if (written && expected > 0) track["writerFps"] = rounded(written / expected);
        } else if (params->codec_type == AVMEDIA_TYPE_AUDIO) track["type"] = "audio";
        else continue;
        tracks.append(track);
    }
    result["tracks"] = tracks;
    avformat_close_input(&format);
    return result;
}
}

class History::Worker : public QObject {
public:
    explicit Worker(QString folder) : root(std::move(folder)) {}
    QDir root;
    std::unique_ptr<PerfMeter> meter;
    QString run = uniqueId();
    QDate lastClean;
    CapturePace last;
    int requested = 0;
    bool failed = false;
    QStringList days() {
        const auto today = QDateTime::currentDateTimeUtc().date();
        // Only files created by this recorder, never a user's exports.
        static const QRegularExpression pattern("^perf-(\\d{4}-\\d{2}-\\d{2})(?:-a|-b)?\\.jsonl$");
        QStringList paths;
        for (const auto& entry : root.entryInfoList({"perf-*.jsonl"}, QDir::Files | QDir::NoSymLinks, QDir::Name)) {
            const auto date = QDate::fromString(pattern.match(entry.fileName()).captured(1), Qt::ISODate);
            if (!date.isValid() || date > today) continue;
            if (date.daysTo(today) >= 7) { QFile::remove(entry.absoluteFilePath()); continue; }
            paths << entry.absoluteFilePath();
        }
        lastClean = today;
        return paths;
    }
    bool append(const QString& time, int session, const QString& kind, QJsonObject data) {
        if (!root.mkpath(".")) return false;
        const auto today = QDateTime::currentDateTimeUtc().date();
        if (lastClean != today) days();
        const auto stem = root.filePath("perf-" + today.toString(Qt::ISODate));
        const auto path = stem + "-b.jsonl";
        const auto previous = stem + "-a.jsonl";
        data["utc"] = time; data["run"] = run; data["session"] = session; data["event"] = kind;
        const auto line = QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
        if (QFileInfo(path).size() + line.size() > 8LL * 1024 * 1024) {
            if (QFile::exists(previous) && !QFile::remove(previous)) return false;
            if (!QFile::rename(path, previous)) return false;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite | QIODevice::Append)) return false;
        if (kind == "app_start" && file.size() > 0) {
            // Separate a partial last line left by a crash from this new run.
            if (!file.seek(file.size()-1)) return false;
            if (file.read(1) != "\n" && file.write("\n") != 1) return false;
        }
        return file.write(line) == line.size() && file.flush();
    }
    QString exportFiles(const QString& folder) {
        if (folder.isEmpty() || !QDir().mkpath(folder)) return {};
        const auto path = QDir(folder).filePath("Clipsapp-Perf-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-") + uniqueId() + ".jsonl");
        QTemporaryFile output(path + ".XXXXXX");
        if (!output.open()) return {};
        qint64 count = 0;
        for (const auto& filePath : days()) {
            QFile input(filePath);
            if (!input.open(QIODevice::ReadOnly)) return {};
            while (!input.atEnd()) {
                auto line = input.readLine();
                if (line.isEmpty() || input.error() != QFileDevice::NoError) return {};
                // Ignore a truncated line following an unexpected termination.
                if (!line.endsWith('\n') || !QJsonDocument::fromJson(line).isObject()) continue;
                if (output.write(line) != line.size()) return {};
                ++count;
            }
        }
        if (!count || !output.flush() || !output.rename(path)) return {};
        output.setAutoRemove(false);
        return path;
    }
    void write(History* owner, const QString& time, int session, const QString& kind, QJsonObject data) {
        if (append(time, session, kind, data)) return;
        if (!failed) { failed = true; emit owner->writeFailed(); }
    }
};
History::History(const QString& folder) : worker(new Worker(folder)) {
    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    thread.start(QThread::LowPriority);
    event("app_start", {{"schema",4},{"version",QCoreApplication::applicationVersion()},
        {"offsetSec",QDateTime::currentDateTime().offsetFromUtc()},{"periodMs",10000}});
    QMetaObject::invokeMethod(worker, [w=worker] { w->meter = std::make_unique<PerfMeter>(); }, Qt::QueuedConnection);
    connect(&timer, &QTimer::timeout, this, &History::tick);
    timer.start(10000);
#ifdef Q_OS_WIN
    // Sample foreground transitions only. Never listen to keys, enumerate
    // window titles, or persist the handle. Ignore transient null windows.
    connect(&focusTimer, &QTimer::timeout, this, [this] {
        const auto window = reinterpret_cast<quintptr>(GetForegroundWindow());
        if (!window || window == foreground) return;
        if (foreground) event("foreground_change");
        foreground = window;
    });
#endif
}
History::~History() {
    timer.stop(); focusTimer.stop();
    event("app_stop");
    // Process all queued records, including final MP4 metadata, before exit.
    QMetaObject::invokeMethod(worker, [] {}, Qt::BlockingQueuedConnection);
    thread.quit(); thread.wait();
}
void History::begin(const RecordingProfile& profile, bool replay, CaptureWindow window) {
    ++session; active = true; pressure = false;
    const auto& v = profile.video;
#ifdef Q_OS_WIN
    if (!v.targetId.startsWith("synthetic")) {
        foreground = reinterpret_cast<quintptr>(GetForegroundWindow());
        focusTimer.start(250);
    }
#endif
    QMetaObject::invokeMethod(worker, [w=worker, fps=v.fps] { w->last = {}; w->requested = fps; }, Qt::QueuedConnection);
    int sources = 0;
    for (const auto& source : profile.sources) if (source.enabled) ++sources;
    event("capture_start", {{"window",captureWindowName(window)},{"width",v.width},{"height",v.height},{"fps",v.fps},{"codec",v.codec},
        {"retryRequested",!v.targetId.startsWith("synthetic") && frameRetryEnabled(v.fps)},
        {"encoder",v.encoder},{"mbps",v.bitrateMbps},{"effort",v.effort},{"rateControl",v.rateControl},
        {"quality",v.quality},{"screen",v.targetId.startsWith("screen:")},{"sources",sources},
        {"replay",replay},{"storage",profile.replay.storage},{"bufferSec",profile.replay.durationSeconds}});
}
void History::event(const QString& kind, QJsonObject data) {
    QMetaObject::invokeMethod(worker, [this,w=worker,id=active ? session : 0,time=timestamp(),kind,data] {
        w->write(this,time,id,kind,data);
    }, Qt::QueuedConnection);
}
bool History::sharedEncoderBusy(const QJsonObject& load, bool alreadyBusy) {
    for (const auto& value : load.value("videoEncodePct").toArray()) {
        const auto engine = value.toObject();
        const double own = engine.value("perf").toDouble(), total = engine.value("total").toDouble();
        if (own > 0 && total - own >= 5 && total >= (alreadyBusy ? 85 : 90)) return true;
    }
    return false;
}
void History::sample(const CaptureStats& stats, const CapturePace& pace, bool replay, bool ending, bool error,
                     QList<FrameIncident> incidents) {
    QJsonObject data;
    if (active) {
        data = {{"bufferSec",rounded(stats.seconds)},{"bufferBytes",stats.bytes},{"encoder",stats.encoder},
            {"queueCapacity",stats.queueCapacity},{"nvencPreset",stats.nvencPreset},{"nvencDelay",stats.nvencDelay},
            {"recording",stats.recording},{"recordingBytes",stats.recordingBytes},{"replay",replay},
            {"silentSources",int(stats.silent.size())},{"screenLost",stats.screenLost},{"fallback",!stats.standIn.isEmpty()}};
    }
    if (auto* log = appLog()) {
        data["warningsTotal"] = qint64(log->warnings());
        data["audioWarningsTotal"] = qint64(log->audioWarnings());
        data["errorsTotal"] = qint64(log->errors());
    }
    QMetaObject::invokeMethod(worker, [this,w=worker,id=active ? session : 0,time=timestamp(),data,pace,ending,error,incidents]() mutable {
        if (!ending) {
            const auto load = w->meter->sample();
            data["load"] = load;
            if (id && load.value("gpuCounters").toBool()) {
                // Flags are contemporaneous observations, not causes of a loss.
                double peak = 0;
                for (const auto& entry : load.value("videoEncodePct").toArray()) {
                    const auto engine = entry.toObject();
                    if (engine["perf"].toDouble() > 0) peak = std::max(peak, engine["total"].toDouble());
                }
                data["gpuPressure"] = QJsonObject{{"graphicsHigh",load["system3dPct"].toDouble() >= 85},
                    {"encoderHigh",peak >= 90},{"sharedHigh",History::sharedEncoderBusy(load,false)}};
            }
            if (id) QMetaObject::invokeMethod(this, [this,load,id] {
                if (active && id == session) pressure = sharedEncoderBusy(load,pressure);
            }, Qt::QueuedConnection);
        }
        if (!incidents.isEmpty()) {
            QJsonArray rows;
            for (const auto& i : incidents) {
                rows.append(QJsonObject{{"utc",QDateTime::fromMSecsSinceEpoch(i.utcMs).toUTC().toString(Qt::ISODateWithMs)},
                    {"sec",i.second},{"window",captureWindowName(i.window)},{"lost",i.lost},{"skip",i.largestSkip},{"wakeUs",i.wake},{"readUs",i.read},
                    {"queueUs",i.queueUs},{"queueDrops",i.queueDrops},{"precedingSendUs",i.precedingSendUs},
                    {"sendUs",i.send},{"receiveUs",i.receive},{"audioUs",i.audio},{"outputUs",i.output}});
            }
            data["incidents"] = rows;
        }
        if (id) {
            data["period"] = timings(pace,w->last,w->requested);
            w->last = pace;
            if (ending) { data["total"] = timings(pace,{},w->requested); data["error"] = error; }
        }
        w->write(this,time,id,ending ? "capture_stop" : "sample",data);
    }, Qt::QueuedConnection);
    if (ending) { focusTimer.stop(); foreground = 0; pressure = false; active = false; }
}
void History::file(const QString& kind, const QString& path, double seconds, quint64 frames, bool incomplete) {
    QMetaObject::invokeMethod(worker, [this,w=worker,id=session,time=timestamp(),kind,path,seconds,frames,incomplete] {
        auto result = inspectMp4(path,seconds,frames);
        result["incomplete"] = incomplete;
        w->write(this,time,id,kind,result);
    }, Qt::QueuedConnection);
}
void History::exportTo(const QString& directory) {
    QMetaObject::invokeMethod(worker, [this,w=worker,directory] {
        const auto path = w->exportFiles(directory);
        emit exported(path,path.isEmpty() ? trText("Vérifiez l’espace disponible et les droits d’écriture.") :
            w->failed ? trText("Certains relevés n’ont pas pu être enregistrés.") : QString());
    }, Qt::QueuedConnection);
}
}
