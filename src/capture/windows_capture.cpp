#include "replay_engine.h"
#include "core/i18n.h"
#include "frame_retry.h"
#include "frame_queue.h"
#include "core/capture_pace.h"
#include "core/replay_buffer.h"
#include "platform/fine_wait.h"
#include "platform/replay_disk.h"
#include "platform/system_load.h"
#include "platform/windows_audio.h"
#include "platform/windows_video.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QTemporaryFile>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

namespace clipsapp {
namespace {
constexpr AVRational microseconds{1, 1000000};
void check(int result, const QString& operation) {
    if (result < 0) { char message[AV_ERROR_MAX_STRING_SIZE]; av_strerror(result, message, sizeof(message)); throw std::runtime_error((trText(operation) + ": " + QString::fromUtf8(message)).toStdString()); }
}
struct Frame { AVFrame* p = av_frame_alloc(); ~Frame() { av_frame_free(&p); } };
struct InputStamp {
    qint64 pts = 0, sequence = 0, lateUs = 0, readUs = 0, retriedUs = -1;
    qint64 composed = 0, queuedAt = 0, arrivals = 0;
    CaptureWindow mode = CaptureWindow::Unknown;
    bool repeated = false;
};
struct VideoInput {
    Frame frame;
    InputStamp stamp;
    VideoInput() { if (!frame.p) throw std::bad_alloc(); }
    VideoInput(const VideoInput&) = delete;
    VideoInput& operator=(const VideoInput&) = delete;
    friend void swap(VideoInput& a, VideoInput& b) noexcept {
        std::swap(a.frame.p, b.frame.p);
        std::swap(a.stamp, b.stamp);
    }
};
struct Packet { AVPacket* p = av_packet_alloc(); ~Packet() { av_packet_free(&p); } };
struct Codec { AVCodecContext* p = nullptr; ~Codec() { avcodec_free_context(&p); } };
using Parameters = std::shared_ptr<AVCodecParameters>;
struct Stream { Parameters parameters; AVRational timeBase; QString title; };
Parameters parameters(AVCodecContext* codec) {
    Parameters result(avcodec_parameters_alloc(), [](auto* item) { avcodec_parameters_free(&item); });
    if (!result) throw std::bad_alloc();
    check(avcodec_parameters_from_context(result.get(), codec), QStringLiteral("Paramètres de la piste")); return result;
}
struct AudioEncoder {
    Codec codec; Frame frame;
    QString id, name;
    std::vector<std::unique_ptr<WindowsAudio>> sources;
    int stream = 0;
};
void testFrame(AVFrame* frame, const VideoSettings& video, qint64 position) {
    frame->format = AV_PIX_FMT_YUV420P; frame->width = video.width; frame->height = video.height;
    check(av_frame_get_buffer(frame, 0), QStringLiteral("Image de test"));
    for (int y = 0; y < video.height; ++y) for (int x = 0; x < video.width; ++x)
        frame->data[0][y * frame->linesize[0] + x] = ((x / 24 + y / 24 + position / 15) % 2) ? 190 : 64;
    for (int plane = 1; plane < 3; ++plane) for (int y = 0; y < video.height / 2; ++y)
        std::fill_n(frame->data[plane] + y * frame->linesize[plane], video.width / 2, plane == 1 ? 96 : 160);
}
int writeFile(void* opaque, const uint8_t* data, int size) {
    auto* file = static_cast<QFileDevice*>(opaque); const auto written = file->write(reinterpret_cast<const char*>(data), size);
    return written == size ? size : AVERROR(EIO);
}
int64_t seekFile(void* opaque, int64_t offset, int whence) {
    auto* file = static_cast<QFileDevice*>(opaque);
    if (whence == AVSEEK_SIZE) return file->size();
    const int mode = whence & ~AVSEEK_FORCE;
    qint64 position = offset;
    if (mode == SEEK_CUR) position += file->pos(); else if (mode == SEEK_END) position += file->size(); else if (mode != SEEK_SET) return AVERROR(EINVAL);
    return file->seek(position) ? position : AVERROR(EIO);
}
// The tracks of a clip or a recording, as their encoders describe them.
void addStreams(AVFormatContext* format, const QList<Stream>& streams) {
    for (const auto& stream : streams) {
        auto* output = avformat_new_stream(format, nullptr); if (!output) throw std::bad_alloc();
        check(avcodec_parameters_copy(output->codecpar, stream.parameters.get()), QStringLiteral("Copie de la piste"));
        output->time_base = stream.timeBase;
        av_dict_set(&output->metadata, "handler_name", stream.title.toUtf8().constData(), 0);
        if (output->codecpar->codec_id == AV_CODEC_ID_HEVC) output->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1');
        output->disposition = stream.parameters->codec_type == AVMEDIA_TYPE_VIDEO ? AV_DISPOSITION_DEFAULT : 0;
    }
}
// Translate errors in check() only if FFmpeg fails, never on every packet.
enum class PacketOutput { Clip, Recording };
void writePacket(AVFormatContext* format, AVPacket* packet, const EncodedPacket& item, qint64 baseUs, PacketOutput output) {
    // Read one at a time: a buffer kept on disk never comes back into memory as a whole.
    check(av_new_packet(packet, int(item.bytes())), output == PacketOutput::Clip ? QStringLiteral("Paquet du clip") : QStringLiteral("Paquet de l'enregistrement"));
    item.copyTo(packet->data);
    packet->stream_index = item.stream;
    const auto timeBase = format->streams[item.stream]->time_base;
    packet->pts = av_rescale_q(item.ptsUs - baseUs, microseconds, timeBase);
    packet->dts = av_rescale_q(item.dtsUs - baseUs, microseconds, timeBase);
    packet->duration = av_rescale_q(item.durationUs, microseconds, timeBase);
    if (item.keyframe) packet->flags |= AV_PKT_FLAG_KEY;
    check(av_interleaved_write_frame(format, packet), output == PacketOutput::Clip ? QStringLiteral("Écriture du clip") : QStringLiteral("Écriture de l'enregistrement"));
    av_packet_unref(packet);
}
ExportResult writeSnapshot(const ReplaySnapshot& snapshot, const QList<Stream>& streams, const QString& path) {
    ExportResult result{path, {}, snapshot.seconds()};
    if (snapshot.packets.isEmpty()) { result.error = trText("Le buffer ne contient pas encore de clip décodable."); return result; }
    QTemporaryFile file(QFileInfo(path).absolutePath() + QStringLiteral("/.clipsapp-XXXXXX.tmp"));
    AVFormatContext* format = nullptr; AVIOContext* io = nullptr;
    try {
        if (QFile::exists(path)) throw std::runtime_error(trText("Le fichier de destination existe déjà.").toStdString());
        if (!file.open()) throw std::runtime_error(file.errorString().toStdString());
        check(avformat_alloc_output_context2(&format, nullptr, "mp4", nullptr), QStringLiteral("Création du clip MP4"));
        auto* buffer = static_cast<unsigned char*>(av_malloc(65536));
        if (!buffer) throw std::bad_alloc();
        io = avio_alloc_context(buffer, 65536, 1, static_cast<QFileDevice*>(&file), nullptr, writeFile, seekFile);
        if (!io) { av_free(buffer); throw std::bad_alloc(); }
        format->pb = io; format->flags |= AVFMT_FLAG_CUSTOM_IO;
        addStreams(format, streams);
        check(avformat_write_header(format, nullptr), QStringLiteral("En-tête du clip"));
        Packet packet;
        for (const auto& item : snapshot.packets) writePacket(format, packet.p, item, snapshot.startUs, PacketOutput::Clip);
        check(av_write_trailer(format), QStringLiteral("Finalisation du clip")); avio_flush(io);
        check(io->error, QStringLiteral("Écriture du fichier"));
        // A second save can have completed since the first existence check.
        // Publish in the same folder, without replacing an existing clip.
        if (!file.flush() || !file.rename(path)) throw std::runtime_error(file.errorString().toStdString());
        file.setAutoRemove(false);
    } catch (const std::exception& error) { result.error = trText("Sauvegarde impossible : ") + QString::fromUtf8(error.what()); }
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    if (format) avformat_free_context(format);
    return result;
}
// A recording written as it comes, by a thread of its own, in fragmented MP4: each fragment (one per
// group of pictures, every 2 s) is complete on disk as soon as it is written, so a recording cut by
// a crash or a power failure stays readable up to its last fragment. It starts on a picture a video
// can start on, and keeps 1 GiB free on its drive.
class Recording {
public:
    Recording(QString path, const QList<Stream>& streams) : m_path(std::move(path)), m_file(m_path), m_ended(streams.size(), false) {
        // Creation and the existence check must be a single operation. On failure
        // we do not own this path and must never remove it.
        if (!m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly | QIODevice::Unbuffered))
            throw std::runtime_error(m_file.errorString().toStdString());
        try {
            check(avformat_alloc_output_context2(&m_format, nullptr, "mp4", nullptr), QStringLiteral("Création de l'enregistrement"));
            addStreams(m_format, streams);
            auto* buffer = static_cast<unsigned char*>(av_malloc(65536));
            if (!buffer) throw std::bad_alloc();
            m_format->pb = avio_alloc_context(buffer, 65536, 1, static_cast<QFileDevice*>(&m_file), nullptr, writeFile, seekFile);
            if (!m_format->pb) { av_free(buffer); throw std::bad_alloc(); }
            m_format->flags |= AVFMT_FLAG_CUSTOM_IO;
            // A fragment goes to the file as soon as it is complete, not when the write buffer fills.
            m_format->flush_packets = 1;
            AVDictionary* options = nullptr; av_dict_set(&options, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
            const int status = avformat_write_header(m_format, &options); av_dict_free(&options); check(status, QStringLiteral("En-tête de l'enregistrement"));
            m_thread = std::thread([this] { run(); });
        } catch (...) { close(); QFile::remove(m_path); throw; }
    }
    ~Recording() { stop(); if (m_thread.joinable()) m_thread.join(); close(); }
    // Never waits: a disk far behind stops the recording rather than the capture.
    void push(EncodedPacket packet) {
        {
            std::lock_guard lock(m_mutex);
            if (m_stopping) return;
            // The encoders are shared with replay. Finish each stream at the
            // requested media time, including audio arriving after the shortcut.
            if (m_endUs >= 0) {
                if (m_ended[packet.stream]) return;
                if (packet.ptsUs >= m_endUs) {
                    m_ended[packet.stream] = true;
                    if (std::all_of(m_ended.cbegin(), m_ended.cend(), [](bool ended) { return ended; })) {
                        m_stopping = true; m_changed.notify_one();
                    }
                    return;
                }
            }
            if (m_pending + packet.bytes() > pendingLimit) { m_error = trText("Le disque n'écrit pas assez vite"); m_stopping = true; }
            else { m_pending += packet.bytes(); m_queue.push_back(std::move(packet)); }
        }
        m_changed.notify_all();
    }
    void finishAt(qint64 endUs) {
        std::lock_guard lock(m_mutex);
        if (m_endUs < 0) m_endUs = endUs;
    }
    // What was given is written, then the file is completed.
    void stop() { { std::lock_guard lock(m_mutex); m_stopping = true; } m_changed.notify_all(); }
    bool done() const { return m_done; }
    void wait() { if (m_thread.joinable()) m_thread.join(); }
    double seconds() const { return m_seconds; }
    qint64 bytes() const { return m_bytes; }
    RecordingResult result() const { std::lock_guard lock(m_mutex); return {m_path, m_error, m_seconds, m_kept, m_writtenFrames}; }
private:
    static constexpr qint64 pendingLimit = 512LL * 1048576;
    void run() {
        quint64 writtenFrames = 0;
        Packet packet; qint64 base = 0, firstShown = 0; bool started = false; auto nextSpaceCheck = std::chrono::steady_clock::now();
        const auto fail = [this](const QString& error) { std::lock_guard lock(m_mutex); if (m_error.isEmpty()) m_error = error; m_stopping = true; };
        for (;;) {
            std::deque<EncodedPacket> batch;
            {
                std::unique_lock lock(m_mutex);
                m_changed.wait(lock, [&] { return m_stopping || !m_queue.empty(); });
                if (m_queue.empty()) break;
                batch.swap(m_queue);
            }
            qint64 handled = 0; bool broken; { std::lock_guard lock(m_mutex); broken = !m_error.isEmpty(); }
            for (const auto& item : batch) {
                handled += item.bytes();
                if (broken) continue;
                // It starts on a picture a video can start on; the sound before it is not kept.
                if (!started) {
                    if (item.stream != 0 || !item.keyframe) continue;
                    base = item.dtsUs; firstShown = item.ptsUs; started = true;
                }
                if (item.ptsUs < firstShown && item.stream != 0) continue;
                try {
                    writePacket(m_format, packet.p, item, base, PacketOutput::Recording);
                    if (item.stream == 0) ++writtenFrames;
                    if (item.stream == 0) m_seconds = std::max<double>(m_seconds, (item.ptsUs + item.durationUs - firstShown) / 1000000.0);
                    m_kept = true;
                } catch (const std::exception& error) { av_packet_unref(packet.p); fail(QString::fromUtf8(error.what())); broken = true; }
            }
            m_bytes = avio_tell(m_format->pb);
            { std::lock_guard lock(m_mutex); m_pending -= handled; }
            // The drive is looked at every 10 s: below 1 GiB free, the recording ends there, complete.
            if (std::chrono::steady_clock::now() >= nextSpaceCheck) {
                nextSpaceCheck = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                const QStorageInfo volume(QFileInfo(m_path).absolutePath());
                if (volume.isValid() && volume.bytesAvailable() < 1073741824LL) fail(trText("Le disque est presque plein"));
            }
        }
        if (m_kept) {
            const int status = av_write_trailer(m_format); avio_flush(m_format->pb);
            if (status < 0 || m_format->pb->error < 0) fail(trText("Fin de l'enregistrement incomplète"));
            m_bytes = avio_tell(m_format->pb);
        }
        close();
        if (m_seconds > 0) qInfo(qUtf8Printable(trText("Enregistrement : %llu images écrites, %.2f i/s sur %.3f s.")),
            qulonglong(writtenFrames), double(writtenFrames) / m_seconds.load(), m_seconds.load());
        // Stopped before its first picture, a recording leaves nothing behind.
        if (!m_kept) { QFile::remove(m_path); std::lock_guard lock(m_mutex); if (m_error.isEmpty()) m_error = trText("Arrêté avant sa première image"); }
        m_writtenFrames = writtenFrames;
        m_done = true;
    }
    void close() {
        if (m_format) {
            if (m_format->pb) { av_freep(&m_format->pb->buffer); avio_context_free(&m_format->pb); }
            avformat_free_context(m_format); m_format = nullptr;
        }
        m_file.close();
    }
    QString m_path; QFile m_file; QList<bool> m_ended; qint64 m_endUs = -1;
    AVFormatContext* m_format = nullptr;
    mutable std::mutex m_mutex; std::condition_variable m_changed;
    std::deque<EncodedPacket> m_queue; qint64 m_pending = 0; bool m_stopping = false; QString m_error;
    std::atomic<double> m_seconds{0}; std::atomic<qint64> m_bytes{0}; std::atomic_bool m_kept{false}, m_done{false};
    quint64 m_writtenFrames = 0;
    std::thread m_thread;
};
// Audio processing deliberately lags video by 120 ms. Pin the video window at
// the shortcut and collect only the remaining AAC packets. The export worker
// waits independently of the capture and UI threads, even during shutdown.
class PendingAudio {
public:
    PendingAudio(qsizetype streams, qint64 limit) : m_until(limit), m_ends(streams, -1) {}
    bool offer(const EncodedPacket& packet, const QByteArray& data) {
        std::lock_guard lock(m_mutex);
        if (m_done) return false;
        if (packet.ptsUs < m_until) {
            auto copy = packet;
            copy.file.reset(); copy.data = data;
            m_packets.append(std::move(copy));
        }
        m_ends[packet.stream] = packet.ptsUs + packet.durationUs;
        m_ready.notify_one();
        return true;
    }
    void complete(ReplaySnapshot& snapshot) {
        if (snapshot.packets.isEmpty()) return;
        QList<qint64> initial(m_ends.size(), -1);
        for (const auto& packet : std::as_const(snapshot.packets))
            if (packet.stream) initial[packet.stream] = packet.ptsUs + packet.durationUs;
        std::unique_lock lock(m_mutex);
        m_ready.wait_for(lock, std::chrono::milliseconds(300), [&] {
            for (qsizetype i = 1; i < initial.size(); ++i)
                if (std::max(initial[i], m_ends[i]) + 1 < snapshot.endUs) return false;
            return true;
        });
        m_done = true;
        const auto extra = m_packets;
        lock.unlock();
        const auto before = snapshot.packets.size();
        for (const auto& packet : extra)
            if (packet.ptsUs >= snapshot.startUs && packet.ptsUs < snapshot.endUs) snapshot.packets.append(packet);
        if (before == snapshot.packets.size()) return;
        const auto byTime = [](const auto& a, const auto& b) { return a.dtsUs < b.dtsUs; };
        auto split = snapshot.packets.begin() + before;
        std::stable_sort(split, snapshot.packets.end(), byTime);
        std::inplace_merge(snapshot.packets.begin(), split, snapshot.packets.end(), byTime);
    }
private:
    std::mutex m_mutex;
    std::condition_variable m_ready;
    bool m_done = false;
    qint64 m_until;
    QList<qint64> m_ends;
    QList<EncodedPacket> m_packets;
};
class WindowsCapture final : public CaptureBackend {
public:
    WindowsCapture(RecordingProfile profile, bool synthetic = false, int probeDelay = -1)
        : m_profile(std::move(profile)), m_synthetic(synthetic), m_probeDelay(probeDelay),
          m_buffer(qint64(m_profile.replay.durationSeconds) * 1000000, qint64(onDisk() ? m_profile.replay.diskLimitMiB : m_profile.replay.memoryLimitMiB) * 1048576) {}
    CapturePace pace() const override { QMutexLocker lock(&m_mutex); return m_pace; }
    QList<FrameIncident> takeIncidents() override { QMutexLocker lock(&m_mutex); return std::exchange(m_incidents, {}); }
    CaptureStats stats() const override {
        QMutexLocker lock(&m_mutex);
        const bool recording = m_recording && !m_recording->done();
        return {m_buffer.seconds(), m_buffer.bytes(), m_frames, m_encoder, m_warning, m_lost, m_silent, recording, recording ? m_recording->seconds() : 0, recording ? m_recording->bytes() : 0, m_bufferError, m_screenLost, m_standIn, m_pace.images ? m_profile.video.fps * (1.0 - m_lost) : 0.0, m_freshFps, m_preset, m_delay, m_queueCapacity};
    }
    CaptureReport report() const override {
        QMutexLocker lock(&m_mutex);
        if (m_method.isEmpty() && !m_pace.images) return {};
        const auto& video = m_profile.video; QStringList lines;
        lines << trText("Lecture de l'écran : %1.").arg(m_method.isEmpty() ? trText("image de test") : m_method);
        lines << trText("Encodage : %1, %2 × %3 à %4 FPS ; fil de capture en priorité %5.").arg(m_encoderUsed.isEmpty() ? trText("pas encore choisi") : m_encoderUsed).arg(video.width).arg(video.height).arg(video.fps).arg(m_boosted ? trText("haute") : trText("normale"));
        lines << trText("Depuis le démarrage, %1 s : %2").arg(m_paceSeconds).arg(paceSummary(m_pace));
        if (m_pace.queued) {
            lines << trText("NVENC %1 · file de %2 images · attente moyenne %3 µs · %4 images évincées · %5 échéances manquées à la capture.")
                .arg(m_preset).arg(m_queueCapacity).arg(m_pace.queueUs / m_pace.queued).arg(m_pace.queueDrops).arg(m_pace.sourceMisses);
        }
        lines << trText("Cadence moyenne : %1 i/s sur %2 demandées, répétitions comprises.")
            .arg(QString::number(m_pace.fps(video.fps), 'f', 2).replace('.', englishUi() ? '.' : ',')).arg(video.fps);
        if (m_pace.images) {
            lines << trText("Images renouvelées par la capture : %1 i/s. La cadence du jeu peut être différente.")
                .arg(QString::number(m_pace.freshFps(video.fps), 'f', 2).replace('.', englishUi() ? '.' : ','));
            lines << trText("Encodeur vidéo, temps moyen en µs · envoi %1 · récupération %2.")
                .arg(m_pace.sendUs / m_pace.images).arg(m_pace.receiveUs / m_pace.images);
        }
        if (const auto verdict = paceVerdict(m_pace); !verdict.isEmpty()) lines << verdict;
        if (m_pace.images && m_pace.delivered) {
            const auto rate = double(m_pace.delivered) * video.fps / (m_pace.images + m_pace.lost);
            lines << trText("Images reçues de la source, y compris celles remplacées avant encodage : %1, soit %2 i/s.")
                .arg(m_pace.delivered).arg(QString::number(rate, 'f', 2).replace('.', englishUi() ? '.' : ','));
        }
        if (m_window.images) lines << trText("Dernière période mesurée, %1 s : %2").arg(m_windowSeconds).arg(paceSummary(m_window));
        if (const auto load = loadSummary(m_load); !load.isEmpty()) lines << trText("Charge du PC pendant cette période : %1.").arg(load);
        if (!m_worst.isEmpty()) lines << trText("Pire période, à %1 : %2").arg(m_worstAt, m_worst);
        return {lines, m_pace.lostShare(), paceVerdict(m_pace), m_adapter, m_encoderUsed};
    }
    QString startRecording(const QString& path) override {
        QMutexLocker lock(&m_mutex);
        if (m_recording) return trText("Un enregistrement est déjà en cours.");
        if (m_streams.isEmpty()) return trText("Le replay démarre encore. Réessayez dans un instant.");
        const auto streams = m_streams;
        lock.unlock();
        try {
            auto recording = std::make_unique<Recording>(path, streams);
            lock.relock();
            if (m_recording || m_streams.isEmpty() || m_finishing) return trText("La capture a changé pendant le démarrage.");
            // It begins with the group of pictures already in the buffer: up to 2 s before it was asked.
            for (auto& packet : m_buffer.fromLastKeyframe()) recording->push(std::move(packet));
            m_recording = std::move(recording);
        } catch (const std::exception& error) { return trText("Enregistrement impossible : ") + QString::fromUtf8(error.what()); }
        return {};
    }
    void stopRecording() override { QMutexLocker lock(&m_mutex); if (m_recording) m_recording->finishAt(m_submittedEndUs); }
    void setBuffering(bool on) override {
        QMutexLocker lock(&m_mutex); m_buffering = on; m_bufferError.clear();
        // Stopped, the replay lets go of its seconds: their memory, or their files on disk.
        if (!on) m_buffer.clear();
    }
    RecordingResult takeRecording() override {
        QMutexLocker lock(&m_mutex);
        // Its thread has ended: letting it go waits for nothing.
        if (m_recording && m_recording->done()) { m_finished = m_recording->result(); m_recording.reset(); }
        return std::exchange(m_finished, {});
    }
    ExportTask prepareSave(const QString& path) const override {
        QMutexLocker lock(&m_mutex);
        std::shared_ptr<PendingAudio> tail;
        if (m_streams.size() > 1 && m_buffer.seconds() > 0) {
            tail = std::make_shared<PendingAudio>(m_streams.size(), m_buffer.videoEndUs());
            m_pendingAudio.emplace_back(tail);
        }
        return [window = m_buffer, streams = m_streams, path, tail] {
            auto snapshot = window.snapshot();
            if (tail) tail->complete(snapshot);
            return writeSnapshot(snapshot, streams, path);
        };
    }
    QString run(std::atomic_bool& stop, const std::function<void(QString)>& ready) override {
        const auto cleanup = qScopeGuard([this] {
            QMutexLocker lock(&m_mutex);
            m_buffer.clear(); m_streams.clear(); m_frames = 0;
            m_encoder.clear(); m_warning.clear(); m_lost = 0; m_silent.clear(); m_screenLost = false; m_standIn.clear();
            // Its files go with the last packet that uses them, once a clip being saved is written.
            lock.unlock(); m_disk.reset();
        });
        // Before that, a recording under way is completed: what was encoded is all in its file.
        const auto recordingEnd = qScopeGuard([this] {
            std::unique_ptr<Recording> recording; { QMutexLocker lock(&m_mutex); m_finishing = true; recording.swap(m_recording); }
            if (!recording) return;
            recording->stop(); recording->wait();
            QMutexLocker lock(&m_mutex); m_finished = recording->result();
        });
        try {
            const auto& video = m_profile.video;
            // A capture that only records sets its buffer up when the replay is started, if ever.
            if (onDisk() && m_buffering) openDisk();
            std::unique_ptr<WindowsVideo> nativeVideo;
            Frame frame;
            if (m_synthetic && m_probeDelay < 0) {
                testFrame(frame.p, video, 0);
            } else {
                nativeVideo = std::make_unique<WindowsVideo>(video, stop, m_probeDelay >= 0);
                { QMutexLocker lock(&m_mutex); m_warning = nativeVideo->warning(); m_screenLost = nativeVideo->lost(); m_standIn = nativeVideo->standIn(); m_method = nativeVideo->method(); m_adapter = nativeVideo->adapter(); }
                const auto deadline = windowsClock100ns() + 50000000;
                while (!stop && !nativeVideo->read(frame.p)) {
                    if (windowsClock100ns() >= deadline) throw std::runtime_error(trText("Aucune image reçue. Affichez la fenêtre choisie avant d'activer le replay.").toStdString());
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                if (stop) return {};
            }
            const qint64 audioEpoch = windowsClock100ns();
            Codec encoder; openVideo(encoder, frame.p);
            std::vector<std::unique_ptr<AudioEncoder>> audio;
            int streamIndex = 1;
            for (const auto& track : m_profile.tracks) {
                QList<AudioSource> selected;
                for (const auto& sourceConfig : m_profile.sources) if (sourceConfig.enabled && sourceConfig.trackId == track.id) selected.append(sourceConfig);
                if (selected.isEmpty()) continue;
                if (streamIndex > 16) throw std::runtime_error(trText("Cette version prend en charge jusqu'à 16 pistes audio actives.").toStdString());
                auto item = std::make_unique<AudioEncoder>(); item->id = track.id; item->name = track.name; item->stream = streamIndex++;
                openAudio(*item);
                if (!m_synthetic) for (const auto& sourceConfig : selected) {
                    if (stop) return {};
                    auto configured = sourceConfig;
                    if (configured.kind == SourceKind::ApplicationMix) configured.excludedApplications = applicationExclusions(configured, m_profile);
                    auto capture = std::make_unique<WindowsAudio>(configured); capture->start(audioEpoch); item->sources.push_back(std::move(capture));
                }
                audio.push_back(std::move(item));
            }
            { QMutexLocker lock(&m_mutex); m_streams.append({parameters(encoder.p), encoder.p->time_base, trText("Vidéo")});
              for (const auto& item : audio) m_streams.append({parameters(item->codec.p), item->codec.p->time_base, item->name}); }
            if (stop) return {};
            if (nativeVideo) for (int i = 0; i < 3; ++i) { av_frame_unref(frame.p); nativeVideo->read(frame.p); }
            // WGC, D3D conversion and topology stay on the original thread.
            // Only the NVENC worker may consume a second reference to a texture.
            const auto timeBase = encoder.p->time_base;
            const bool queued = nativeVideo && m_encoder.endsWith("_nvenc")
                && !qEnvironmentVariableIsSet("CLIPSAPP_PERF_SERIAL") && nativeVideo->protectContext();
            const qint64 epoch = windowsClock100ns();
            const qint64 audioOffset = (epoch - audioEpoch) * 48000 / 10000000;
            // An image taken late is still stamped on time: the wait must not add its own jitter.
            const FineWait pause(true);
            const bool tryAgain = !m_synthetic && frameRetryEnabled(video.fps);
            FrameRetry retry(video.fps, tryAgain);
            qint64 retriedUs = -1;
            // One sleep until the image is due, not a thousand short ones per second: the timer is as
            // exact over 16 ms as over one. Never more than 40 ms at a time, so that stopping stays immediate.
            const auto waitUntil = [&](qint64 deadline) { for (qint64 left; !stop && (left = deadline - (windowsClock100ns() - epoch)) > 0;) pause.waitTicks(std::min<qint64>(left, 400000)); };
            // The capture thread goes before a game that keeps every core busy, as the threads of the sound do:
            // it sleeps nearly all the time, and an image it takes late is an image lost.
            const int ownPriority = GetThreadPriority(GetCurrentThread()); const bool boosted = !qEnvironmentVariableIsSet("CLIPSAPP_PERF_NORMAL_CPU") && SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            const auto calm = qScopeGuard([ownPriority] { SetThreadPriority(GetCurrentThread(), ownPriority); });
            { QMutexLocker lock(&m_mutex); m_boosted = boosted; m_encoderUsed = m_encoder; m_queueCapacity = queued ? FrameQueue<VideoInput>::capacity : 0; }
            qInfo(qUtf8Printable(trText("Capture : file vidéo de %d images, seconde lecture %s.")), m_queueCapacity, tryAgain ? "active" : "inactive");
            ready(m_encoder);
            qint64 audioPosition = 0;
            qint64 videoPosition = 0;
            // Images encoded and images given up, second by second, over the last five.
            struct Second { int kept = 0, skipped = 0, fresh = 0; };
            std::deque<Second> seconds(1); qint64 second = 0;
            // What each image cost, stage by stage: over the period being measured, and since the start.
            // How busy the machine is, looked at beside the capture once it loses images: a period that lost some says both.
            const LoadWatch machine; CapturePace period, whole; qint64 periodSince = 0, lateUs = 0, readUs = 0; bool repeated = false; int said = 0;
            quint64 deliveredBefore = nativeVideo ? nativeVideo->delivered() : 0;
            if (nativeVideo) repeated = !nativeVideo->fresh();
            if (deliveredBefore && !repeated) --deliveredBefore;
            const auto sinceUs = [&](qint64 from100ns) { return (windowsClock100ns() - epoch - from100ns) / 10; };
            // The whole capture in one line when it ends, whatever ended it.
            const auto account = qScopeGuard([&] {
                whole.merge(period); if (!whole.images) return;
                const auto verdict = paceVerdict(whole);
                qInfo(qUtf8Printable(trText("Capture : bilan de %lld s : %s%s%s")), qlonglong(second), qUtf8Printable(paceSummary(whole)), verdict.isEmpty() ? "" : " ", qUtf8Printable(verdict));
                QMutexLocker lock(&m_mutex); m_pace = whole; m_paceSeconds = second;
            });
            qint64 videoEnd = 0;
            constexpr qint64 audioGrace = 1200000;
            auto encodeAudioUntil = [&](qint64 elapsed100ns, bool final = false) {
                // Leave 120 ms for input callbacks and driver buffering; missing input is silence.
                const qint64 available = std::max<qint64>(0, (elapsed100ns - (final ? 0 : audioGrace)) * 48000 / 10000000);
                while (!audio.empty() && audioPosition + (final ? 0 : 1023) < available && (final || !stop)) {
                    // AAC requires a complete frame. Leave its unused tail
                    // silent without advancing input clocks beyond videoEnd.
                    const int needed = int(std::min<qint64>(1024, available - audioPosition));
                    for (auto& item : audio) {
                        check(av_frame_make_writable(item->frame.p), QStringLiteral("Buffer audio"));
                        auto* left = reinterpret_cast<float*>(item->frame.p->data[0]); auto* right = reinterpret_cast<float*>(item->frame.p->data[1]);
                        std::fill_n(left, 1024, 0.0f); std::fill_n(right, 1024, 0.0f);
                        if (m_synthetic) for (int sample = 0; sample < needed; ++sample) {
                            const float value = float(0.12 * std::sin(2 * 3.141592653589793 * (220 + item->stream * 110) * double(audioPosition + sample) / 48000)); left[sample] = value; right[sample] = value;
                        }
                        else for (auto& input : item->sources) {
                            const auto error = input->error(); if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
                            input->mix(audioPosition + audioOffset, needed, left, right);
                        }
                        for (int sample = 0; sample < 1024; ++sample) { left[sample] = std::clamp(left[sample], -1.0f, 1.0f); right[sample] = std::clamp(right[sample], -1.0f, 1.0f); }
                        item->frame.p->pts = audioPosition; encode(item->codec.p, item->frame.p, item->stream);
                    }
                    audioPosition += 1024;
                }
            };
            // These counters, the codecs, the replay pages and the output
            // queues have one writer, even during a simultaneous recording.
            qint64 expectedPts = 0, expectedSequence = 0;
            // Only the generated pattern probe can exercise a stalled consumer.
            const int probeStall = m_probeDelay >= 0 && m_synthetic
                ? std::clamp(qEnvironmentVariableIntValue("CLIPSAPP_PERF_PROBE_STALL_MS"), 0, 200) : 0;
            std::atomic_bool busyEncoder{false};
            const auto consume = [&](AVFrame* input, const InputStamp& stamp) {
                const auto pts = stamp.pts;
                const auto lateUs = stamp.lateUs, readUs = stamp.readUs, retriedUs = stamp.retriedUs;
                const auto mode = stamp.mode;
                const bool repeated = stamp.repeated;
                // A sequence gap becomes visible on the first frame AFTER a
                // stall. Preserve the previous submission time independently.
                const auto precedingSendUs = m_sendUs;
                const qint64 encodeFrom = windowsClock100ns() - epoch;
                const auto waitUs = queued ? std::max<qint64>(0, (encodeFrom - stamp.queuedAt) / 10) : 0;
                if (probeStall && stamp.sequence == video.fps)
                    std::this_thread::sleep_for(std::chrono::milliseconds(probeStall));
                m_outputTicks = 0;
                input->pts = pts; encode(encoder.p, input, 0);
                videoEnd = av_rescale_q(pts + 1, timeBase, AVRational{1, 10000000});
                { QMutexLocker lock(&m_mutex); ++m_frames; m_submittedEndUs = videoEnd / 10; }
                const qint64 videoOutputUs = m_outputTicks / 10;
                const qint64 encodeUs = sinceUs(encodeFrom) - videoOutputUs, soundFrom = windowsClock100ns() - epoch;
                encodeAudioUntil(std::min(videoEnd, windowsClock100ns() - epoch));
                const qint64 outputUs = m_outputTicks / 10;
                const qint64 soundUs = sinceUs(soundFrom) - (outputUs - videoOutputUs);
                ++seconds.back().kept;
                if (!repeated) ++seconds.back().fresh;
                // Sequence gaps are evictions. PTS gaps also include deadlines
                // missed before capture. Never count either kind twice.
                const auto drops = stamp.sequence - expectedSequence;
                const int lostNow = int(pts - expectedPts);
                expectedSequence = stamp.sequence + 1; expectedPts = pts + 1;
                seconds.back().skipped += lostNow;
                if (queued) {
                    ++period.queued; period.queueUs += waitUs; period.queueDrops += drops;
                    if (waitUs > 1000000 / video.fps) ++period.queueLate;
                    period.sourceMisses += lostNow - drops;
                    period.lost += lostNow;
                }
                period.add(video.fps, lateUs, readUs, encodeUs, soundUs, queued ? 0 : lostNow, repeated, outputUs);
                period.sendUs += m_sendUs; period.receiveUs += m_receiveUs;
                period.observeWindow(mode, video.fps, lateUs, m_sendUs, lostNow, repeated);
                if (tryAgain) {
                    if (retriedUs >= 0) {
                        ++period.retries; period.retryUs += retriedUs; period.retryLost += lostNow;
                        if (!repeated) ++period.recovered;
                    }
                    busyEncoder.store(lostNow || waitUs + encodeUs + soundUs + outputUs >= 750000 / video.fps, std::memory_order_relaxed);
                }
                if (nativeVideo) {
                    const auto composed = stamp.composed;
                    const auto age = composed > 0 && composed <= epoch + encodeFrom
                        ? (epoch + encodeFrom - composed) / 10 : -1;
                    period.observeInput(stamp.arrivals, age);
                }
                // The load of the machine is only looked at around the images lost: it explains them, and looking is not free.
                if (lostNow) {
                    const FrameIncident incident{(windowsClock100ns() - epoch) / 10000000,
                        QDateTime::currentMSecsSinceEpoch(), lostNow, lostNow, lateUs, readUs,
                        m_sendUs, m_receiveUs, soundUs, outputUs, mode, waitUs, drops, precedingSendUs};
                    {
                        QMutexLocker lock(&m_mutex);
                        if (!m_incidents.isEmpty() && m_incidents.last().second == incident.second)
                            m_incidents.last().include(incident);
                        else {
                            if (m_incidents.size() >= 60) m_incidents.removeFirst();
                            m_incidents.append(incident);
                        }
                    }
                    machine.need();
                }
                if (const qint64 now = (windowsClock100ns() - epoch) / 10000000; now != second) {
                    second = now; int encoded = 0, lost = 0, fresh = 0;
                    for (const auto& s : seconds) { encoded += s.kept; lost += s.skipped; fresh += s.fresh; }
                    QStringList silent; for (const auto& item : audio) for (const auto& input : item->sources) if (!input->unavailable().isEmpty()) silent.append(input->source().name);
                    // A period ends every ten seconds, every minute once three of them have been written: a capture
                    // that loses images all evening must not push everything else out of the journal.
                    const bool ended = second - periodSince >= (said < 3 ? 10 : 60); QString line, worst; MachineLoad load;
                    if (ended) {
                        load = machine.latest();
                        if (period.lostShare() >= 0.005) {
                            const auto busy = loadSummary(load);
                            line = QStringLiteral("%1 %2%3").arg(paceSummary(period), paceVerdict(period), busy.isEmpty() ? QString() : trText(" Au même moment : %1.").arg(busy));
                            qWarning(qUtf8Printable(trText("Capture : en %lld s, %s")), qlonglong(second - periodSince), qUtf8Printable(line)); ++said;
                        }
                    }
                    {
                        QMutexLocker lock(&m_mutex); m_lost = encoded + lost ? double(lost) / (encoded + lost) : 0; m_silent = silent;
                        m_freshFps = double(fresh) * video.fps / std::max(1, encoded + lost);
                        m_pace = whole; m_pace.merge(period); m_paceSeconds = second;
                        if (ended) {
                            m_window = period; m_windowSeconds = second - periodSince; m_load = load;
                            if (!line.isEmpty() && period.lostShare() >= m_worstShare) { m_worstShare = period.lostShare(); m_worst = line; m_worstAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")); }
                        }
                    }
                    if (ended) { whole.merge(period); period = {}; periodSince = second; }
                    seconds.emplace_back(); while (seconds.size() > 5) seconds.pop_front();
                }
            };
            FrameQueue<VideoInput> queue;
            std::thread consumer;
            std::exception_ptr failure;
            const auto join = [&] {
                queue.finish();
                if (consumer.joinable()) consumer.join();
            };
            auto drain = qScopeGuard(join);
            if (queued) {
                consumer = std::thread([&] {
                    try {
                        if (boosted) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
                        VideoInput item;
                        while (queue.take(item)) {
                            consume(item.frame.p, item.stamp);
                            av_frame_unref(item.frame.p);
                        }
                    } catch (...) {
                        failure = std::current_exception();
                        queue.finish();
                    }
                });
            }
            VideoInput outgoing;
            qint64 sequence = 0, lastStatus = 0;
            while (!stop) {
                const auto now = windowsClock100ns() - epoch;
                auto& stamp = outgoing.stamp;
                stamp = {};
                stamp.pts = videoPosition; stamp.sequence = sequence++; stamp.mode = windowMode();
                stamp.lateUs = lateUs; stamp.readUs = readUs; stamp.repeated = repeated; stamp.retriedUs = retriedUs;
                if (nativeVideo) {
                    const auto delivered = nativeVideo->delivered();
                    stamp.arrivals = delivered - deliveredBefore;
                    deliveredBefore = delivered;
                    stamp.composed = nativeVideo->compositionTime100ns();
                    if (now / 10000000 != lastStatus) {
                        lastStatus = now / 10000000;
                        QMutexLocker lock(&m_mutex);
                        m_screenLost = nativeVideo->lost(); m_standIn = nativeVideo->standIn();
                        m_warning = nativeVideo->warning(); m_method = nativeVideo->method(); m_adapter = nativeVideo->adapter();
                    }
                }
                if (queued) {
                    check(av_frame_ref(outgoing.frame.p, frame.p), QStringLiteral("Référence de texture GPU"));
                    stamp.queuedAt = windowsClock100ns() - epoch;
                    if (!queue.push(outgoing)) break;
                    av_frame_unref(outgoing.frame.p); // immediately release any displaced texture
                } else {
                    consume(frame.p, stamp);
                    if (!nativeVideo) av_frame_unref(frame.p);
                }
                ++videoPosition;
                const auto due = av_rescale_q(windowsClock100ns() - epoch, AVRational{1, 10000000}, timeBase);
                if (tryAgain) retry.submitted(!repeated, due > videoPosition || busyEncoder.load(std::memory_order_relaxed), lateUs + readUs);
                videoPosition = std::max(videoPosition, qint64(due));
                retriedUs = -1;
                const auto nextDeadline = av_rescale_q(videoPosition, timeBase, AVRational{1, 10000000});
                const bool early = windowsClock100ns() - epoch < nextDeadline;
                waitUntil(nextDeadline);
                if (stop) break;
                if (nativeVideo) {
                    const qint64 woken = windowsClock100ns() - epoch; lateUs = early ? std::max<qint64>(0, (woken - nextDeadline) / 10) : 0;
                    const bool allowRetry = tryAgain && nativeVideo->compositionTime100ns() > 0;
                    nativeVideo->read(frame.p);
                    if (allowRetry && !nativeVideo->fresh() && !nativeVideo->lost() && !stop) {
                        const auto start = windowsClock100ns() - epoch;
                        const int wait = retry.waitUs((start - nextDeadline) / 10);
                        if (wait) {
                            pause.waitTicks(wait * 10);
                            if (stop) break;
                            nativeVideo->read(frame.p);
                            retriedUs = sinceUs(start);
                            retry.completed(nativeVideo->fresh(), retriedUs);
                        }
                    }
                    readUs = sinceUs(woken); repeated = !nativeVideo->fresh(); continue;
                }
                testFrame(frame.p, video, videoPosition);
            }
            join(); drain.dismiss();
            if (failure) std::rethrow_exception(failure);
            // Only drain on final shutdown. The other consumer can otherwise
            // keep using these encoders after one file is closed.
            encode(encoder.p, nullptr, 0);
            bool needsTail = m_synthetic;
            {
                QMutexLocker lock(&m_mutex);
                needsTail = needsTail || (m_recording && !m_recording->done()) ||
                    std::any_of(m_pendingAudio.begin(), m_pendingAudio.end(), [](const auto& audio) { return !audio.expired(); });
            }
            if (needsTail && !audio.empty()) {
                const auto left = std::clamp<qint64>(videoEnd + audioGrace - (windowsClock100ns() - epoch), 0, audioGrace);
                if (!m_synthetic && left > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(left * 100));
                encodeAudioUntil(videoEnd, true);
            }
            for (auto& item : audio) encode(item->codec.p, nullptr, item->stream);
            return {};
        } catch (const std::exception& error) { return QString::fromUtf8(error.what()); }
    }
private:
    void openVideo(Codec& result, AVFrame* first) {
        const auto& video = m_profile.video;
        const int nvDelay = m_probeDelay >= 0 ? m_probeDelay
            : qEnvironmentVariableIsSet("CLIPSAPP_PERF_SYNC_NVENC") ? 0 : video.fps >= 120 ? 3 : 2;
        QStringList candidates;
        if (m_synthetic && m_probeDelay < 0) candidates = {"libopenh264"};
        // Last, the encoder of the card as Windows offers it (Media Foundation): it does not depend on the
        // version of NVENC that FFmpeg asks for, which the GTX 900 and 1000 no longer get from NVIDIA.
        else if (video.encoder == "auto") candidates = {video.codec + "_nvenc", video.codec + "_amf", video.codec + "_mf"};
        else if (video.encoder == "nvenc" || video.encoder == "amf" || video.encoder == "mf") candidates = {video.codec + '_' + video.encoder};
        else throw std::runtime_error(trText("Encodeur inconnu : choisissez Automatique, NVIDIA NVENC, AMD AMF ou Windows dans les réglages.").toStdString());
        const bool constantQuality = video.rateControl == "quality", thorough = video.effort == "thorough";
        const char* nvPreset = thorough ? "p5" : qEnvironmentVariableIntValue("CLIPSAPP_PERF_P3") == 1 ? "p3" : "p4";
        const qint64 bitrate = qint64(video.bitrateMbps) * 1000000;
        const QByteArray quality = QByteArray::number(video.quality);
        QStringList errors;
        for (const auto& name : candidates) {
            const auto* codec = avcodec_find_encoder_by_name(name.toUtf8().constData()); if (!codec) { errors.append(name + trText(": absent")); continue; }
            const bool nvenc = name.endsWith("nvenc"), amf = name.endsWith("amf"), windows = name.endsWith("_mf");
            // Each step asks a little less of the GPU, down to what every card of the family accepts:
            // B-frames used as references, then plain B-frames, then none. The buffer lives in memory,
            // so nothing here is tuned for latency.
            for (int step = nvenc && thorough ? 2 : amf ? 1 : 0; step >= 0; --step) {
                avcodec_free_context(&result.p); result.p = avcodec_alloc_context3(codec); if (!result.p) throw std::bad_alloc();
                auto* context = result.p; context->width = video.width; context->height = video.height;
                context->time_base = {1, video.fps}; context->framerate = {video.fps, 1}; context->gop_size = video.fps * 2;
                context->max_b_frames = 0; context->pix_fmt = AVPixelFormat(first->format);
                context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                context->sample_aspect_ratio = {1, 1}; context->color_primaries = AVCOL_PRI_BT709; context->color_trc = AVCOL_TRC_BT709; context->colorspace = AVCOL_SPC_BT709;
                if (first->hw_frames_ctx) context->hw_frames_ctx = av_buffer_ref(first->hw_frames_ctx);
                // The last resort on AMD is a plain constant bitrate, which every driver accepts.
                const bool legacy = amf && step == 0, tuned = (nvenc || amf || windows) && !legacy;
                // A target lets hard scenes borrow from calm ones; a constant quality only knows its ceiling.
                context->bit_rate = tuned && constantQuality ? 0 : bitrate;
                context->rc_max_rate = tuned && !constantQuality ? bitrate * 3 / 2 : bitrate;
                context->rc_buffer_size = int(tuned ? bitrate * 2 : bitrate);
                AVDictionary* options = nullptr;
                const auto set = [&options](const char* key, const char* value) { av_dict_set(&options, key, value, 0); };
                if (nvenc) {
                    set("preset", nvPreset); set("tune", "hq"); set("rc", "vbr"); // Keep two frames in flight at high rates so fetching the
                    // previous bitstream can overlap the next GPU submission.
                    set("delay", QByteArray::number(nvDelay).constData());
                    if (constantQuality) set("cq", quality.constData());
                    if (step >= 1) context->max_b_frames = 2;
                    if (step == 2) set("b_ref_mode", "middle");
                } else if (windows) {
                    // Only the chip of the card, never a software encoder of Windows. A constant quality goes from 0 to 100 there.
                    set("hw_encoding", "1");
                    // Windows starts from the plainest profile of H.264, which compresses worst.
                    if (video.codec == QLatin1String("h264")) context->profile = AV_PROFILE_H264_HIGH;
                    if (constantQuality) { set("rate_control", "quality"); set("quality", QByteArray::number(std::clamp(100 - (video.quality - 10) * 4, 1, 100)).constData()); }
                    else set("rate_control", "pc_vbr");
                } else if (legacy) {
                    set("usage", "lowlatency"); set("rc", "cbr");
                } else if (amf) {
                    set("usage", "transcoding"); set("quality", thorough ? "quality" : "speed");
                    if (constantQuality) { set("rc", "cqp"); for (const char* key : {"qp_i", "qp_p", "qp_b"}) set(key, quality.constData()); }
                    else set("rc", "vbr_peak");
                }
                const int status = avcodec_open2(context, codec, &options); av_dict_free(&options);
                if (status >= 0) {
                    if (nvenc) qInfo(qUtf8Printable(trText("Capture : NVENC %s, délai de sortie %d images, %d images B.")), nvPreset, nvDelay, context->max_b_frames);
                    QMutexLocker lock(&m_mutex); m_encoder = name;
                    if (nvenc) { m_preset = QString::fromLatin1(nvPreset).toUpper(); m_delay = nvDelay; }
                    return;
                }
                char message[AV_ERROR_MAX_STRING_SIZE]; av_strerror(status, message, sizeof(message));
                // FFmpeg says « Function not implemented » when the driver offers an older NVENC than it needs.
                errors.append(name + ": " + (nvenc && status == AVERROR(ENOSYS) ? trText("pilote NVIDIA trop ancien pour NVENC (version 610 ou plus récente requise)") : QString::fromUtf8(message)));
                if (nvenc && status == AVERROR(ENOSYS)) break;
            }
        }
        throw std::runtime_error((trText("Aucun encodeur matériel disponible. Vérifiez le pilote GPU et le codec choisi.\n") + errors.join('\n')).toStdString());
    }
    void openAudio(AudioEncoder& item) {
        const auto* codec = avcodec_find_encoder(AV_CODEC_ID_AAC); if (!codec) throw std::runtime_error(trText("Encodeur AAC indisponible.").toStdString());
        item.codec.p = avcodec_alloc_context3(codec); if (!item.codec.p) throw std::bad_alloc();
        auto* context = item.codec.p; context->sample_rate = 48000; context->sample_fmt = AV_SAMPLE_FMT_FLTP;
        av_channel_layout_default(&context->ch_layout, 2); context->time_base = {1, 48000}; context->bit_rate = 192000; context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        check(avcodec_open2(context, codec, nullptr), QStringLiteral("Encodeur audio AAC"));
        item.frame.p->nb_samples = context->frame_size; item.frame.p->format = context->sample_fmt; item.frame.p->sample_rate = context->sample_rate;
        check(av_channel_layout_copy(&item.frame.p->ch_layout, &context->ch_layout), QStringLiteral("Canaux audio"));
        if (context->frame_size != 1024) throw std::runtime_error(trText("Taille de trame AAC inattendue.").toStdString());
        check(av_frame_get_buffer(item.frame.p, 0), QStringLiteral("Allocation audio"));
    }
    void encode(AVCodecContext* encoder, AVFrame* frame, int stream) {
        const auto begin = stream == 0 ? windowsClock100ns() : 0;
        check(avcodec_send_frame(encoder, frame), QStringLiteral("Encodage de la piste"));
        const auto sent = stream == 0 ? windowsClock100ns() : 0;
        Packet& packet = m_packet;
        int status;
        while ((status = avcodec_receive_packet(encoder, packet.p)) >= 0) {
            const qint64 outputStarted = windowsClock100ns();
            EncodedPacket item; item.stream = stream;
            item.ptsUs = av_rescale_q(packet.p->pts, encoder->time_base, microseconds); item.dtsUs = av_rescale_q(packet.p->dts, encoder->time_base, microseconds);
            const auto duration = packet.p->duration > 0 ? packet.p->duration : (stream == 0 ? 1 : 1024);
            item.durationUs = av_rescale_q(duration, encoder->time_base, microseconds); item.keyframe = packet.p->flags & AV_PKT_FLAG_KEY;
            const auto* bytes = reinterpret_cast<const char*>(packet.p->data);
            QByteArray data;
            // The recording gets the bytes themselves, shared, not their place on disk.
            const bool buffering = m_buffering;
            const bool paged = m_poolVideo && buffering && !stream && !onDisk() && packet.p->size > 0;
            if (paged) m_pages.store(item,bytes,packet.p->size);
            else data = QByteArray(bytes, packet.p->size);
            if (buffering && onDisk()) {
                try {
                    if (!m_disk) openDisk();
                    m_disk->store(item, data);
                } catch (const std::exception& error) {
                    QMutexLocker lock(&m_mutex);
                    if (m_buffering) {
                        m_buffering = false;
                        m_bufferError = trText("Replay sur disque interrompu : ") + QString::fromUtf8(error.what());
                        m_buffer.clear();
                    }
                }
            } else if (buffering && !paged) item.data = data;
            {
                QMutexLocker lock(&m_mutex);
                if (item.stream && !m_pendingAudio.empty()) {
                    const auto end = std::remove_if(m_pendingAudio.begin(), m_pendingAudio.end(), [&](const auto& weak) {
                        auto pending = weak.lock();
                        return !pending || !pending->offer(item, data);
                    });
                    m_pendingAudio.erase(end, m_pendingAudio.end());
                }
                if (m_recording) {
                    auto live = item;
                    if (!paged) { live.file.reset(); live.data = std::move(data); }
                    m_recording->push(std::move(live));
                }
                if (buffering && m_buffering && (item.file || !item.data.isEmpty())) m_buffer.push(std::move(item));
            }
            if (!m_buffering) m_pages.clear();
            if (!m_buffering && m_disk) {
                // A slow writer can still be finishing a saved clip. Joining it
                // here would stall video and audio in the active recording.
                (void)QtConcurrent::run([disk = std::move(m_disk)]() mutable { disk.reset(); });
            }
            av_packet_unref(packet.p);
            m_outputTicks += windowsClock100ns() - outputStarted;
        }
        if (!stream) {
            m_sendUs = (sent - begin) / 10;
            m_receiveUs = std::max<qint64>(0, (windowsClock100ns() - sent - m_outputTicks) / 10);
        }
        if (status != AVERROR(EAGAIN) && status != AVERROR_EOF) check(status, QStringLiteral("Sortie de l'encodeur"));
    }
    bool onDisk() const { return m_profile.replay.storage == QLatin1String("disk"); }
    // The folder of the buffer on disk, with room for what it should hold. Throws otherwise.
    void openDisk() {
        const auto folder = replayDiskFolder(m_profile.replay); auto disk = std::make_unique<ReplayDisk>(folder);
        // What it should hold, a little more for safety; never more than its ceiling.
        const qint64 needed = std::min<qint64>(m_profile.replay.diskLimitMiB, qint64(std::ceil(estimatedBufferMiB(m_profile))) + 256) * 1048576;
        const QStorageInfo volume(folder);
        if (volume.isValid() && volume.bytesAvailable() < needed)
            throw std::runtime_error(trText("Pas assez de place pour le buffer dans « %1 » : %2 Gio libres, %3 Gio nécessaires. Libérez de la place, choisissez un autre dossier ou réduisez la durée.")
                .arg(QDir::toNativeSeparators(folder)).arg(volume.bytesAvailable() / 1073741824.0, 0, 'f', 1).arg(needed / 1073741824.0, 0, 'f', 1).toStdString());
        m_disk = std::move(disk);
    }
    RecordingProfile m_profile;
    bool m_synthetic; int m_probeDelay;
    mutable QMutex m_mutex;
    ReplayBuffer m_buffer;
    VideoPages m_pages;
    const bool m_poolVideo = !qEnvironmentVariableIsSet("CLIPSAPP_PERF_UNPOOLED");
    mutable std::vector<std::weak_ptr<PendingAudio>> m_pendingAudio;
    // Only while the replay runs, on the disk; used by the capture thread alone.
    std::unique_ptr<ReplayDisk> m_disk;
    // The recording under way, and the last one that ended, until it is taken.
    std::unique_ptr<Recording> m_recording; RecordingResult m_finished;
    // Whether the replay keeps its seconds, and why it could not.
    std::atomic_bool m_buffering{true}; QString m_bufferError;
    QList<Stream> m_streams;
    QString m_encoder, m_warning, m_preset;
    int m_queueCapacity = 0, m_delay = 0;
    qint64 m_outputTicks = 0;
    Packet m_packet;
    qint64 m_sendUs = 0, m_receiveUs = 0;
    QList<FrameIncident> m_incidents;
    quint64 m_frames = 0; qint64 m_submittedEndUs = 0; bool m_finishing = false;
    double m_lost = 0, m_freshFps = 0;
    QStringList m_silent;
    bool m_screenLost = false; QString m_standIn;
    // For the diagnostic, kept once the capture has ended: how the screen is read, what the images cost
    // since the start and over the last period measured, the load of the machine then, the worst period.
    QString m_method, m_adapter, m_encoderUsed, m_worst, m_worstAt; bool m_boosted = false;
    CapturePace m_pace, m_window; qint64 m_paceSeconds = 0, m_windowSeconds = 0; MachineLoad m_load; double m_worstShare = 0;
};
}
std::shared_ptr<CaptureBackend> createCaptureBackend(const RecordingProfile& profile) { return std::make_shared<WindowsCapture>(profile); }
// Test-only factory: generated video/audio never reads a user's screen or microphone.
std::shared_ptr<CaptureBackend> createPatternBackend(const RecordingProfile& profile, int delay) {
    return std::make_shared<WindowsCapture>(profile, true, std::clamp(delay, 0, 3));
}
std::shared_ptr<CaptureBackend> createSyntheticCaptureBackend(const RecordingProfile& profile) { return std::make_shared<WindowsCapture>(profile, true); }
}
