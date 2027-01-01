#include "track_denoise.h"
#include "core/i18n.h"
#include "ffmpeg_process.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace clipsapp {
namespace {
// Changed when the sound made here changes: what was kept from before is then made again.
constexpr int recipe = 1;
constexpr double pi = 3.14159265358979323846;
// What the cleaned sounds may take on the disk, the oldest going first.
constexpr qint64 keptBytes = 4LL * 1024 * 1024 * 1024;
QString& folderSetting() { static QString folder; return folder; }
QString denoiseFolder() { return folderSetting().isEmpty() ? QDir::temp().filePath(QStringLiteral("clipsapp-denoise")) : folderSetting(); }
// A WAV file of 16-bit samples, read where it lies.
struct PcmView { const qint16* samples = nullptr; qint64 frames = 0; int channels = 0; };
PcmView readPcm(const uchar* data, qint64 size) {
    PcmView view; if (!data || size < 44 || std::memcmp(data, "RIFF", 4) || std::memcmp(data + 8, "WAVE", 4)) return view;
    const auto number = [&](qint64 at, int bytes) { quint32 value = 0; for (int byte = 0; byte < bytes; ++byte) value |= quint32(data[at + byte]) << (8 * byte); return value; };
    int bits = 0;
    for (qint64 at = 12; at + 8 <= size;) {
        const qint64 length = number(at + 4, 4), body = at + 8;
        if (!std::memcmp(data + at, "fmt ", 4) && body + 16 <= size) { view.channels = int(number(body + 2, 2)); bits = int(number(body + 14, 2)); }
        else if (!std::memcmp(data + at, "data", 4)) {
            if (bits != 16 || view.channels < 1) return {};
            view.samples = reinterpret_cast<const qint16*>(data + body); view.frames = std::min(length, size - body) / (2 * view.channels); return view;
        }
        at = body + length + (length & 1);
    }
    return {};
}
template<class Answer> Answer readFile(const QString& path, const std::function<Answer(const PcmView&)>& read) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) return {};
    auto* data = file.map(0, file.size()); const auto view = readPcm(data, file.size());
    return view.samples ? read(view) : Answer{};
}
// The power of one frequency in a block of samples, by the Goertzel recurrence.
double power(const std::vector<float>& block, const std::vector<float>& window, double hz, double rate) {
    const double step = 2 * std::cos(2 * pi * hz / rate); double last = 0, before = 0;
    for (size_t at = 0; at < block.size(); ++at) { const double now = block[at] * window[at] + step * last - before; before = last; last = now; }
    return last * last + before * before - step * last * before;
}
// Old cleaned sounds make room for the new one; those being listened to are held by Windows and stay.
void makeRoom() {
    auto files = QDir(denoiseFolder()).entryInfoList({QStringLiteral("*.wav")}, QDir::Files, QDir::Time);
    qint64 total = 0; for (const auto& file : std::as_const(files)) { total += file.size(); if (total > keptBytes) QFile::remove(file.absoluteFilePath()); }
}
}
QString denoiserExecutable() {
    const QDir folder(QCoreApplication::applicationDirPath());
    return folder.exists(QStringLiteral("runtime/deep-filter.exe")) ? folder.filePath(QStringLiteral("runtime/deep-filter.exe")) : folder.filePath(QStringLiteral("deep-filter.exe"));
}
bool denoiserAvailable() { return QFileInfo(denoiserExecutable()).isExecutable(); }
void setDenoiseFolder(const QString& folder) { folderSetting() = folder; }
QString denoisedTrackPath(const QString& clip, int stream, TrackDenoise mode) {
    const QFileInfo file(clip);
    const auto key = QStringLiteral("%1|%2|%3|%4|%5").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch()).arg(stream).arg(int(mode)).arg(recipe);
    return QDir(denoiseFolder()).filePath(QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".wav"));
}
bool denoisedTrackReady(const QString& clip, int stream, TrackDenoise mode) { return mode != TrackDenoise::None && QFileInfo::exists(denoisedTrackPath(clip, stream, mode)); }
SoundTraits soundTraits(const qint16* stereo, qint64 frames) {
    SoundTraits traits; double together = 0, apart = 0;
    for (qint64 frame = 0; frame < frames; ++frame) { const double left = stereo[frame * 2], right = stereo[frame * 2 + 1]; together += (left + right) * (left + right); apart += (left - right) * (left - right); }
    traits.sameChannels = apart <= together * 0.001;
    // Blocks of 0.4 s at 6 kHz: fine enough to tell a line of the mains from the sound right beside it.
    constexpr int reduction = 8, length = 2400; constexpr double rate = 48000.0 / reduction;
    std::vector<std::vector<float>> blocks; std::vector<std::pair<double, int>> quiet;
    for (qint64 start = 0; start + qint64(length) * reduction <= frames; start += qint64(length) * reduction) {
        std::vector<float> block(length); double energy = 0;
        for (int at = 0; at < length; ++at) { double sum = 0; for (int sample = 0; sample < reduction; ++sample) sum += stereo[(start + at * reduction + sample) * 2] + stereo[(start + at * reduction + sample) * 2 + 1]; block[size_t(at)] = float(sum / (2 * reduction * 32768.0)); energy += block[size_t(at)] * block[size_t(at)]; }
        if (energy > 0) { quiet.push_back({energy, int(blocks.size())}); blocks.push_back(std::move(block)); }
    }
    if (blocks.empty()) return traits;
    // The hum is looked for where nobody speaks: in the quietest third of the track, forty blocks at most.
    std::sort(quiet.begin(), quiet.end()); quiet.resize(std::clamp<size_t>(quiet.size() / 3, 1, 40));
    std::vector<float> window(length); for (int at = 0; at < length; ++at) window[size_t(at)] = float(0.5 - 0.5 * std::cos(2 * pi * at / length));
    const auto level = [&](double hz) { double sum = 0; for (const auto& [energy, block] : quiet) sum += power(blocks[size_t(block)], window, hz, rate); return sum; };
    double best = 0;
    for (const int mains : {50, 60}) {
        QList<int> lines; double strongest = 0, total = 0;
        for (int harmonic = 1; harmonic <= 4; ++harmonic) {
            const int hz = mains * harmonic; const double line = level(hz), beside = (level(hz - 12) + level(hz + 12)) / 2;
            const double above = beside > 0 ? line / beside : 0;
            if (above >= 6.3) { lines.append(hz); total += above; if (harmonic <= 2) strongest = std::max(strongest, above); }
        }
        // A real hum stands out at the mains or at twice the mains, 12 dB over what surrounds it.
        if (strongest >= 15.8 && total > best) { best = total; traits.mainsHz = mains; traits.humHz = lines; }
    }
    return traits;
}
QString humFilter(const SoundTraits& traits) {
    if (traits.humHz.isEmpty()) return {};
    QStringList filters{QStringLiteral("highpass=f=35:p=2")};
    for (const int hz : traits.humHz) filters.append(QStringLiteral("bandreject=f=%1:width_type=q:w=%2").arg(hz).arg(std::min(50, 14 * hz / traits.mainsHz)));
    return filters.join(QLatin1Char(','));
}
double silenceThreshold(const qint16* samples, qint64 frames, int channels) {
    constexpr qint64 length = 960; std::vector<double> levels;
    for (qint64 start = 0; start + length <= frames; start += length) {
        double energy = 0; for (qint64 at = start * channels; at < (start + length) * channels; ++at) energy += double(samples[at]) * samples[at];
        const double decibels = 10 * std::log10(energy / (length * channels * 32768.0 * 32768.0) + 1e-12); if (decibels > -90) levels.push_back(decibels);
    }
    if (levels.empty()) return 0.01;
    std::sort(levels.begin(), levels.end());
    const double quiet = levels[levels.size() / 5], loud = levels[levels.size() * 95 / 100];
    return std::pow(10.0, std::min(-26.0, std::max(loud - 20, quiet + 8)) / 20);
}
bool DenoisedSound::open(const QString& path) {
    m_file.setFileName(path); if (!m_file.open(QIODevice::ReadOnly)) return false;
    const auto view = readPcm(m_file.map(0, m_file.size()), m_file.size()); if (!view.samples || view.channels != 2) { m_file.close(); return false; }
    m_samples = view.samples; m_frames = view.frames; return true;
}
void DenoisedSound::addTo(qint64 first, int count, double volume, float* stereo) const {
    const qint64 from = std::max<qint64>(first, 0), to = std::min(first + count, m_frames); const float gain = float(volume / 32768.0);
    for (qint64 frame = from; frame < to; ++frame) { stereo[(frame - first) * 2] += m_samples[frame * 2] * gain; stereo[(frame - first) * 2 + 1] += m_samples[frame * 2 + 1] * gain; }
}
TrackDenoiser::TrackDenoiser(QObject* parent) : QObject(parent) {}
TrackDenoiser::~TrackDenoiser() { m_waiting.clear(); stopCurrent(); }
TrackDenoise TrackDenoiser::pending(int stream) const {
    if (m_job && m_job->stream == stream) return m_job->mode;
    for (const auto& job : m_waiting) if (job.stream == stream) return job.mode;
    return TrackDenoise::None;
}
void TrackDenoiser::request(const ClipInfo& info, int stream, TrackDenoise mode) {
    cancel(stream); if (mode == TrackDenoise::None) return;
    m_waiting.append({info.path, stream, mode, info.durationMs}); if (!m_job) next();
}
void TrackDenoiser::cancel(int stream) {
    m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [stream](const Job& job) { return job.stream == stream; }), m_waiting.end());
    if (m_job && m_job->stream == stream) { stopCurrent(); next(); }
}
void TrackDenoiser::cancelAll() { m_waiting.clear(); stopCurrent(); }
void TrackDenoiser::stopCurrent() {
    ++m_serial; m_job.reset();
    // Later: this may be said from a signal of that very process.
    if (m_process) { m_process->disconnect(this); m_process->kill(); m_process->waitForFinished(2000); m_process->deleteLater(); m_process = nullptr; }
    m_work.reset();
}
void TrackDenoiser::fail(const QString& error) { const auto job = *m_job; stopCurrent(); emit failed(job.clip, job.stream, job.mode, error); next(); }
QString TrackDenoiser::work(const QString& name) const { return QDir(m_work->path()).filePath(name); }
// One program of the chain, in no window and below what is being played; the next step follows if it went well.
void TrackDenoiser::run(const QString& program, const QStringList& arguments, std::function<void()> then) {
    if (m_process) { m_process->disconnect(this); m_process->deleteLater(); }
    m_process = new QProcess(this); auto* process = m_process; process->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_WIN
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS; });
#endif
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) { if (error == QProcess::FailedToStart && process == m_process) fail(trText("Le programme de réduction du bruit n'a pas pu démarrer.")); });
    connect(process, &QProcess::finished, this, [this, process, then = std::move(then)](int code, QProcess::ExitStatus status) {
        if (process != m_process) return;
        if (code != 0 || status != QProcess::NormalExit) { qWarning(qUtf8Printable(trText("Réduction du bruit : %s")), process->readAll().right(600).constData()); fail(trText("La réduction du bruit de cette piste a échoué.")); return; }
        then();
    });
    process->start(program, arguments);
}
void TrackDenoiser::next() {
    if (m_job || m_waiting.isEmpty()) return;
    m_job = m_waiting.takeFirst();
    if (!denoiserAvailable()) { fail(trText("Le programme de réduction du bruit est absent de cette copie de Clipsapp.")); return; }
    QDir().mkpath(denoiseFolder());
    m_work = std::make_shared<QTemporaryDir>(QDir(denoiseFolder()).filePath(QStringLiteral("work-XXXXXX")));
    if (!m_work->isValid()) { fail(trText("Impossible de préparer la réduction du bruit sur le disque.")); return; }
    // The track on the timeline of the clip, as the export reads it.
    run(ffmpegExecutable(), {"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-i", m_job->clip, "-map", QStringLiteral("0:%1").arg(m_job->stream), "-vn", "-af", "aresample=48000:async=1:first_pts=0,aformat=channel_layouts=stereo", "-t", QString::number(m_job->durationMs / 1000.0, 'f', 3), "-c:a", "pcm_s16le", "-bitexact", "-f", "wav", work("track.wav")}, [this] { extracted(); });
}
void TrackDenoiser::extracted() {
    const auto serial = m_serial; const auto folder = m_work; const auto path = work("track.wav");
    auto* watcher = new QFutureWatcher<SoundTraits>(this);
    connect(watcher, &QFutureWatcher<SoundTraits>::finished, this, [this, watcher, serial] { watcher->deleteLater(); if (serial == m_serial) prepare(watcher->result()); });
    watcher->setFuture(QtConcurrent::run([folder, path] { return readFile<SoundTraits>(path, [](const PcmView& view) { return view.channels == 2 ? soundTraits(view.samples, view.frames) : SoundTraits{}; }); }));
}
void TrackDenoiser::prepare(const SoundTraits& traits) {
    m_mono = traits.sameChannels; QStringList filters; if (const auto hum = humFilter(traits); !hum.isEmpty()) filters.append(hum);
    if (m_mono) filters.append(QStringLiteral("pan=mono|c0=0.5*c0+0.5*c1"));
    if (filters.isEmpty()) { QFile::rename(work("track.wav"), work("prepared.wav")); clean(); return; }
    run(ffmpegExecutable(), {"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-i", work("track.wav"), "-af", filters.join(QLatin1Char(',')), "-c:a", "pcm_s16le", "-bitexact", "-f", "wav", work("prepared.wav")}, [this] { clean(); });
}
void TrackDenoiser::clean() {
    // Normal keeps a little of the room around the voice; the strong level takes all it can, then lowers the silences.
    const bool strong = m_job->mode == TrackDenoise::Strong; QDir().mkpath(work("clean"));
    run(denoiserExecutable(), {"-D", "-a", strong ? "100" : "24", "-o", work("clean"), work("prepared.wav")}, [this, strong] {
        if (!strong) { finish(0); return; }
        const auto serial = m_serial; const auto folder = m_work; const auto path = work("clean/prepared.wav");
        auto* watcher = new QFutureWatcher<double>(this);
        connect(watcher, &QFutureWatcher<double>::finished, this, [this, watcher, serial] { watcher->deleteLater(); if (serial == m_serial) finish(watcher->result()); });
        watcher->setFuture(QtConcurrent::run([folder, path] { return readFile<double>(path, [](const PcmView& view) { return silenceThreshold(view.samples, view.frames, view.channels); }); }));
    });
}
void TrackDenoiser::finish(double threshold) {
    const auto target = denoisedTrackPath(m_job->clip, m_job->stream, m_job->mode), written = work("result.wav");
    const QString seconds = QString::number(m_job->durationMs / 1000.0, 'f', 3); QStringList filters;
    if (threshold > 0) filters.append(QStringLiteral("agate=mode=downward:range=0.1:threshold=%1:ratio=2:attack=8:release=280:knee=4:detection=rms").arg(threshold, 0, 'f', 6));
    filters.append(m_mono ? QStringLiteral("pan=stereo|c0=c0|c1=c0") : QStringLiteral("aformat=channel_layouts=stereo")); filters.append(QStringLiteral("apad=whole_dur=") + seconds);
    run(ffmpegExecutable(), {"-nostdin", "-hide_banner", "-loglevel", "error", "-y", "-i", work("clean/prepared.wav"), "-af", filters.join(QLatin1Char(',')), "-t", seconds, "-c:a", "pcm_s16le", "-bitexact", "-f", "wav", written}, [this, target, written] {
        QFile::remove(target);
        if (!QFile::rename(written, target)) { fail(trText("Impossible de garder le son nettoyé sur le disque.")); return; }
        const auto job = *m_job; stopCurrent(); makeRoom(); emit finished(job.clip, job.stream, job.mode); next();
    });
}
}
