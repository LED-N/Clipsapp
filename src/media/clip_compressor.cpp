#include "clip_compressor.h"
#include "core/i18n.h"
#include "ffmpeg_process.h"
#include <QDir>
#include <QFileInfo>
#include <algorithm>
namespace clipsapp {
namespace {
// HEVC on the graphics card first: NVIDIA, AMD, Intel, then whichever card through Windows; the
// processor's AV1, by far the slowest, only when no card encodes HEVC.
QStringList encodersFor(const CompressSettings& settings) { return settings.processor ? QStringList{"libsvtav1"} : QStringList{"hevc_nvenc", "hevc_amf", "hevc_qsv", "hevc_mf", "libsvtav1"}; }
}
QString compressedSuffix(const QString& path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    // WebM holds neither HEVC nor the sound of every recorder, AVI none of them well: those become MP4.
    return suffix == QLatin1String("mkv") || suffix == QLatin1String("mov") ? suffix : QStringLiteral("mp4");
}
ClipCompressor::ClipCompressor(QObject* parent, QString executable) : QObject(parent), m_executable(std::move(executable)) {
    if (m_executable.isEmpty()) m_executable = ffmpegExecutable();
    watchFfmpeg(m_process, this, m_log, m_progress, [this](qint64 elapsed) { emit progress(int(std::clamp<qint64>(elapsed / std::max<qint64>(1, m_info.durationMs * 10), 0, 99))); });
    connect(&m_process, &QProcess::finished, this, &ClipCompressor::finish);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || !m_running) return;
        m_running = false; m_temporary.reset(); emit failed(trText("Impossible de démarrer la compression : ") + m_process.errorString());
    });
}
ClipCompressor::~ClipCompressor() { if (m_running) { m_cancelled = true; m_process.kill(); m_process.waitForFinished(3000); } }
bool ClipCompressor::start(const ClipInfo& info, const QString& destination, const CompressSettings& settings, QString& error) {
    if (m_running) { error = trText("Une compression est déjà en cours."); return false; }
    const QFileInfo source(info.path), target(destination);
    if (!source.isFile() || info.videoStream < 0 || info.durationMs <= 0) { error = trText("Le clip n'est plus disponible."); return false; }
    if (target.exists() || target.absoluteFilePath().compare(source.absoluteFilePath(), Qt::CaseInsensitive) == 0 || !QDir(target.absolutePath()).exists()) { error = trText("Le fichier compressé n'a pas d'emplacement libre."); return false; }
    if (m_executable.isEmpty() || !QFileInfo(m_executable).isExecutable()) { error = trText("Le moteur de compression FFmpeg est indisponible."); return false; }
    // Written under a name of its own beside the original, on the same drive: taking its place is then a rename.
    m_temporary = std::make_unique<QTemporaryFile>(QDir(target.absolutePath()).filePath(QStringLiteral(".clipsapp-compress-XXXXXX.part")));
    if (!m_temporary->open()) { error = m_temporary->errorString(); m_temporary.reset(); return false; }
    m_temporary->close(); m_info = info; m_destination = target.absoluteFilePath(); m_settings = settings; m_format = compressedSuffix(info.path);
    m_encoders = encodersFor(settings); m_encoder.clear(); m_copyAudio = true; m_cancelled = false; m_running = true; launch(); return true;
}
QStringList ClipCompressor::arguments() const {
    const bool nvenc = m_encoder.endsWith(QLatin1String("nvenc")), amf = m_encoder.endsWith(QLatin1String("amf")), quickSync = m_encoder.endsWith(QLatin1String("_qsv")), windows = m_encoder.endsWith(QLatin1String("_mf")), av1 = m_encoder == QLatin1String("libsvtav1");
    const int level = std::clamp(m_settings.level, 0, 2); const auto& suffix = m_format;
    QStringList args{"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-protocol_whitelist", "file,pipe", "-i", m_info.path,
                     "-map", QStringLiteral("0:%1").arg(m_info.videoStream), "-map", "0:a?", "-c:v", m_encoder, "-fps_mode", "passthrough"};
    // A picture a seek can start on every two seconds, as the replay writes them: the editor moves through it as quickly.
    args << "-g" << QString::number(std::max(1, qRound(m_info.fps * 2)));
    // P4 rather than P6: measured on 1440p60 clips, twice as fast for 1 to 2 % more weight and the same picture (VMAF within 0,25).
    if (nvenc) args << "-preset" << "p4" << "-tune" << "hq" << "-rc" << "vbr" << "-cq" << QStringList{"24", "28", "32"}[level] << "-b:v" << "0" << "-spatial-aq" << "1" << "-temporal-aq" << "1" << "-rc-lookahead" << "32" << "-bf" << "3" << "-pix_fmt" << "yuv420p";
    else if (amf) args << "-usage" << "transcoding" << "-quality" << "quality" << "-rc" << "cqp" << "-qp_i" << QStringList{"22", "26", "30"}[level] << "-qp_p" << QStringList{"24", "28", "32"}[level] << "-pix_fmt" << "yuv420p";
    else if (quickSync) args << "-preset" << "medium" << "-global_quality" << QStringList{"24", "28", "32"}[level] << "-b:v" << "0" << "-pix_fmt" << "nv12";
    else if (windows) args << "-hw_encoding" << "1" << "-rate_control" << "quality" << "-quality" << QStringList{"65", "55", "45"}[level] << "-pix_fmt" << "yuv420p";
    else if (av1) args << "-preset" << "7" << "-crf" << QStringList{"30", "35", "40"}[level] << "-svtav1-params" << "tune=0" << "-pix_fmt" << "yuv420p10le";
    // Never heavier than the original: the graphics card is held under what the original spent.
    if ((nvenc || amf) && m_info.videoBitrate > 0) args << "-maxrate:v" << QString::number(qint64(m_info.videoBitrate * 0.9)) << "-bufsize:v" << QString::number(qint64(m_info.videoBitrate * 1.8));
    if (m_encoder.startsWith(QLatin1String("hevc")) && suffix != QLatin1String("mkv")) args << "-tag:v" << "hvc1";
    // The sound is the original's, track by track; only a container that refuses it has it encoded again.
    if (m_copyAudio) args << "-c:a" << "copy"; else args << "-c:a" << "aac" << "-b:a" << "256k";
    const QString comment = m_info.mixed ? QStringLiteral("%1 · %2").arg(QString::fromUtf8(mixedMark), QString::fromUtf8(compressedMark)) : QString::fromUtf8(compressedMark);
    args << "-map_metadata" << "0" << "-metadata" << QStringLiteral("comment=") + comment;
    if (suffix == QLatin1String("mkv")) args << "-f" << "matroska"; else args << "-movflags" << "+faststart" << "-f" << (suffix == QLatin1String("mov") ? "mov" : "mp4");
    args << "-progress" << "pipe:1" << "-nostats" << m_temporary->fileName();
    return args;
}
void ClipCompressor::launch() {
    if (m_encoder.isEmpty()) m_encoder = m_encoders.takeFirst();
    const auto where = m_encoder == QLatin1String("libsvtav1") ? trText("AV1 sur le processeur") : m_encoder.endsWith(QLatin1String("nvenc")) ? trText("HEVC sur la carte graphique NVIDIA") : m_encoder.endsWith(QLatin1String("amf")) ? trText("HEVC sur la carte graphique AMD")
        : m_encoder.endsWith(QLatin1String("_qsv")) ? trText("HEVC sur la carte graphique Intel") : trText("HEVC sur la carte graphique, par Windows");
    emit stageChanged(trText("Compression %1%2").arg(where, m_copyAudio ? QString() : trText(", son réencodé")));
    m_progress.clear(); m_log.clear(); m_process.start(m_executable, arguments()); emit progress(0);
}
void ClipCompressor::cancel() { if (m_running) { m_cancelled = true; m_process.kill(); } }
void ClipCompressor::finish(int code, QProcess::ExitStatus status) {
    if (!m_running) return;
    m_log = (m_log + m_process.readAllStandardError()).right(32768);
    const bool ok = code == 0 && status == QProcess::NormalExit;
    if (!m_cancelled && !ok) {
        // The next encoder; once none is left, every one again with the sound encoded too.
        if (!m_encoders.isEmpty()) { m_encoder.clear(); launch(); return; }
        if (m_copyAudio) { m_copyAudio = false; m_encoders = encodersFor(m_settings); m_encoder.clear(); launch(); return; }
    }
    m_running = false;
    if (m_cancelled) { m_temporary.reset(); emit cancelled(); return; }
    if (!ok) { m_temporary.reset(); emit failed(trText("La compression a échoué.\n") + QString::fromUtf8(m_log).right(4000)); return; }
    if (!m_temporary->rename(m_destination)) { const auto error = m_temporary->errorString(); m_temporary.reset(); emit failed(trText("Impossible de finaliser le fichier compressé : ") + error); return; }
    m_temporary->setAutoRemove(false); m_temporary.reset(); emit progress(100); emit completed(m_destination);
}
}
