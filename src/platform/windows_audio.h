#pragma once
#include "core/config.h"
#include <memory>
#include <atomic>
#include <vector>

namespace clipsapp {
// Bounded PCM queue, positioned on the Windows QPC clock at 48 kHz.
class WindowsAudio {
public:
    explicit WindowsAudio(const AudioSource& source);
    ~WindowsAudio();
    WindowsAudio(const WindowsAudio&) = delete;
    // A listener in Settings shares these peak counters with the recording
    // stream. Without a recording, meterOnly opens the same source but never
    // queues samples or waits for startup on the GUI thread.
    struct Levels {
        std::atomic_bool watching{false};
        std::atomic<float> left{0},right{0};
        void sample(const std::vector<float>& stereo);
    };
    static std::shared_ptr<Levels> levels(const QString& sourceId);
    void start(qint64 epoch100ns,bool meterOnly=false);
    void mix(qint64 firstSample, int count, float* left, float* right);
    // What ends the capture: the source cannot be followed at all.
    QString error() const;
    // Why the device of the source delivers nothing right now: it is tried again every second,
    // and its track stays silent meanwhile. Empty while it delivers.
    QString unavailable() const;
    const AudioSource& source() const;
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
qint64 windowsClock100ns();
std::vector<unsigned long> applicationProcesses(const QString& executable);
QString windowsVideoOptions(const QString& targetId);
}
