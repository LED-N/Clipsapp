#pragma once
#include "clip_edit.h"
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <optional>
class QProcess;
class QTemporaryDir;
namespace clipsapp {
// The noise of a track, reduced. The clip never changes: the cleaned sound of a track
// is a file of its own, kept aside, that the player reads in place of the track and that the export writes.
// The program that does it, shipped with Clipsapp.
QString denoiserExecutable();
bool denoiserAvailable();
// Where the cleaned sounds are kept. Given once, before any is asked for.
void setDenoiseFolder(const QString& folder);
// The cleaned sound of a track of this clip, whether it was made yet or not. It follows the clip when its file is renamed.
QString denoisedTrackPath(const QString& clip, int stream, TrackDenoise mode);
bool denoisedTrackReady(const QString& clip, int stream, TrackDenoise mode);
// What a track holds, read before it is cleaned.
struct SoundTraits {
    // The same sound in both ears: one is enough to clean.
    bool sameChannels = false;
    // The hum of the mains that stands out of the quietest passages: 50 or 60 Hz, and the lines heard of it. None without a hum.
    int mainsHz = 0; QList<int> humHz;
};
SoundTraits soundTraits(const qint16* stereo, qint64 frames);
// The filters that take that hum out, without touching the voice between its lines; empty without a hum.
QString humFilter(const SoundTraits& traits);
// The level, from 0 to 1, under which a cleaned track is held to be silent: well under its voice, and over what is left of its noise.
double silenceThreshold(const qint16* samples, qint64 frames, int channels);
// A cleaned sound, read in place where it is on the disk.
class DenoisedSound {
public:
    bool open(const QString& path);
    // Adds these samples (48 kHz, from the start of the clip) to a stereo mix, at this volume.
    void addTo(qint64 first, int count, double volume, float* stereo) const;
    qint64 frames() const { return m_frames; }
private:
    QFile m_file;
    const qint16* m_samples = nullptr;
    qint64 m_frames = 0;
};
// Cleans the tracks asked for, one at a time and below the games. Nothing is written in the clip.
class TrackDenoiser final : public QObject {
    Q_OBJECT
public:
    explicit TrackDenoiser(QObject* parent = nullptr);
    ~TrackDenoiser() override;
    // Asked again for a track, the new level replaces the one waiting or under way.
    void request(const ClipInfo& info, int stream, TrackDenoise mode);
    void cancel(int stream);
    void cancelAll();
    bool busy() const { return m_job.has_value() || !m_waiting.isEmpty(); }
    // The level being made for this track, or waiting its turn; None when there is none.
    TrackDenoise pending(int stream) const;
    // Whether it is the one being made now.
    bool running(int stream) const { return m_job && m_job->stream == stream; }
signals:
    void finished(const QString& clip, int stream, TrackDenoise mode);
    void failed(const QString& clip, int stream, TrackDenoise mode, const QString& error);
private:
    struct Job { QString clip; int stream = -1; TrackDenoise mode = TrackDenoise::None; qint64 durationMs = 0; };
    void next();
    void stopCurrent();
    void fail(const QString& error);
    void run(const QString& program, const QStringList& arguments, std::function<void()> then);
    void extracted();
    void prepare(const SoundTraits& traits);
    void clean();
    void finish(double threshold);
    QString work(const QString& name) const;
    QList<Job> m_waiting;
    std::optional<Job> m_job;
    QProcess* m_process = nullptr;
    std::shared_ptr<QTemporaryDir> m_work;
    // What the current job found in the track; and what tells an answer from a job that was given up.
    bool m_mono = false; quint64 m_serial = 0;
};
}
