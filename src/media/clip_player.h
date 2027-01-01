#pragma once
#include "clip_edit.h"
#include "gpu_video.h"
#include <functional>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <QWaitCondition>
#include <algorithm>
#include <atomic>
#include <thread>
namespace clipsapp {
// Brings stereo samples from the level they were at to the one asked for, in a ramp across
// the block: a change of volume is heard without a click. Returns the level reached.
float applyGain(float* stereo, int frames, float from, float to);
struct PlayerSnapshot {
    ClipInfo info;
    QImage image;
    qint64 positionMs = 0;
    qint64 imageMs = -1;
    bool loaded = false, loading = false, playing = false;
    bool parked = false; // The frame and controls remain valid, the decoder has been released.
    // The images go straight from the graphics card to a window: there is none in memory to draw.
    bool direct = false;
    QString error, warning;
};
class ClipPlayer final : public QObject {
    Q_OBJECT
public:
    explicit ClipPlayer(QObject* parent = nullptr, bool audioEnabled = true);
    ~ClipPlayer() override;
    // Presentation: images come out as the edited result (cropped) fitted to this box, pixel for
    // pixel, instead of the light 720p editing preview. Chosen before load(); the box may then change while the clip is shown.
    // The editor asks for the whole image, on which it draws the crop itself.
    void setPresentation(QSize box, bool whole = false);
    // A Quick window presents frames on the display clock. While it plays the timer is only a fallback.
    // Quick keeps a CPU image. It can therefore release the codec on a long
    // pause without removing the picture or changing the edit's playhead.
    void useSceneClock(unsigned pauseMs=10000) { m_sceneClock = true; m_pauseMs=pauseMs; }
    // Chosen before load(): each image that is due is handed over as the card decoded it, from the
    // thread of the player. A clip the card cannot decode still comes out as images in memory.
    void setFrameSink(std::function<void(const GpuFrame&)> sink);
    void load(const QString& path, qint64 initialMs = 0);
    // Stops the reading without waiting: what it held (the file, the decoder of the card) is given back in the background.
    void stop();
    // Nothing is left of the last reading.
    bool idle() const { return m_ended; }
    // Stops it and waits for the file to be free.
    void close();
    // A user heading for Play can reopen a parked reader early. The
    // transport stays paused, without a new public frame or audio device.
    bool prepareResume();
    void setPlaying(bool playing);
    void setSpeed(double value);
    void seek(qint64 milliseconds);
    void step(int frames);
    void setEdit(const ClipEdit& edit);
    // Listening level, 0 to 1, applied to the mix on its way to the speakers. The edit keeps its own volumes.
    void setVolume(double gain) { m_volume = float(std::clamp(gain, 0.0, 1.0)); }
    double volume() const { return m_volume; }
    PlayerSnapshot snapshot() const;
signals:
    void changed();
    void decoderReleased();
private:
    void run(QString path);
    mutable QMutex m_mutex;
    QWaitCondition m_wake;
    QTimer m_timer;
    std::thread m_thread;
    std::atomic_bool m_stop{false};
    std::atomic_bool m_ended{true};
    std::atomic_bool m_decodeCancel{false};
    std::atomic<float> m_volume{1.f};
    PlayerSnapshot m_snapshot;
    ClipEdit m_edit;
    QSize m_presentation; bool m_whole = false;
    std::function<void(const GpuFrame&)> m_sink;
    unsigned m_pauseMs=0;
    int m_step=0;
    double m_speed=1.;
    qint64 m_requestedMs = 0;
    quint64 m_seekSerial = 1, m_revision = 0, m_preparation = 0;
    bool m_playing = false, m_audioEnabled, m_sceneClock = false;
};
}
