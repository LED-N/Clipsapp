#pragma once
#include <QString>
#include <QtGlobal>
namespace clipsapp {
enum class CaptureWindow { Unknown, Visible, Minimized, Tray, Hidden, Count };
QString captureWindowName(CaptureWindow window);
struct WindowPace {
    qint64 frames = 0, repeated = 0, lost = 0, wakeUs = 0, sendUs = 0, slowSends = 0;
};
// What the capture spent on its images over a stretch of time, and what it gave up. An image goes
// through five stages, in the order they weigh on it: the thread is woken for it (late, when the
// processor is busy), the screen is read and converted, the image is encoded, the sound is encoded, packets are queued.
// A journal that only says « images lost » leaves the cause to guesswork; this says which stage ran over.
struct CapturePace {
    enum Stage { Wake, Read, Encode, Sound, Output, StageCount };
    qint64 images = 0, lost = 0, repeated = 0;
    qint64 delivered = 0; // Windows frames read, including those superseded before submission.
    qint64 emptyReads = 0, batchReads = 0, superseded = 0, ageSamples = 0, ageUs = 0;
    qint64 retries = 0, recovered = 0, retryUs = 0, retryLost = 0;
    qint64 queued = 0, queueUs = 0, queueLate = 0, queueDrops = 0, sourceMisses = 0;
    WindowPace byWindow[int(CaptureWindow::Count)]{};
    void observeWindow(CaptureWindow window, int fps, qint64 wake, qint64 send, int skipped, bool repeat);
    void observeInput(qint64 arrivals, qint64 age);
    qint64 sendUs = 0, receiveUs = 0;
    qint64 missed[StageCount]{}; // Dominant stage only on iterations with skipped deadlines.
    double freshFps(int target) const { return images ? fps(target) * double(images - repeated) / images : 0; }
    qint64 sumUs[StageCount]{}, maxUs[StageCount]{};
    // Bounded histogram of whole-frame work in half-millisecond buckets.
    static constexpr int bins = 129;
    qint64 histogram[bins]{};
    qint64 percentileUs(int percentile) const;
    double fps(int requested) const { return images ? requested * (1.0 - lostShare()) : 0; }
    // The images that took longer than their share of time, each counted on the stage that weighed most.
    qint64 over[StageCount]{};
    // One image of a capture at "fps": what each stage took, in microseconds, the images given up
    // after it, and whether the screen had nothing new to show for it.
    void add(int fps, qint64 lateUs, qint64 readUs, qint64 encodeUs, qint64 soundUs, int lostNow, bool repeatedImage, qint64 outputUs = 0);
    void merge(const CapturePace& other);
    double lostShare() const { return images + lost ? double(lost) / double(images + lost) : 0; }
};
// At most one entry per affected second. Detail is for the slowest missed
// deadline, while lost counts every missed slot in that second.
struct FrameIncident {
    qint64 second = -1, utcMs = 0, lost = 0, largestSkip = 0;
    qint64 wake = 0, read = 0, send = 0, receive = 0, audio = 0, output = 0;
    CaptureWindow window = CaptureWindow::Unknown;
    qint64 queueUs = 0, queueDrops = 0, precedingSendUs = 0;
    qint64 elapsed() const { return wake + read + send + receive + audio + output; }
    void include(const FrameIncident& item) {
        const auto count = lost + item.lost;
        const auto drops = queueDrops + item.queueDrops;
        const auto peakSend = precedingSendUs > item.precedingSendUs ? precedingSendUs : item.precedingSendUs;
        if (item.elapsed() >= elapsed()) *this = item;
        lost = count;
        queueDrops = drops;
        precedingSendUs = peakSend;
    }
};
// « 600 images, 37 perdues (5,8 %), 12 répétées faute d'image nouvelle à l'écran. Par image, en moyenne / au pire : … »
QString paceSummary(const CapturePace& pace);
// The stage behind the images lost, in words that say where to look; empty when nothing was lost.
QString paceVerdict(const CapturePace& pace);
// How busy the machine is, in percent; -1 for what could not be measured. "graphics" is the busiest
// 3D engine of the cards, "graphicsTop" the share of it taken by the program that uses it most.
struct MachineLoad { int processor = -1, memory = -1, graphics = -1, encoder = -1, graphicsTop = -1; QString graphicsTopName; };
// « processeur 83 %, mémoire 71 %, carte graphique 99 % (dont Fortnite 91 %), encodeur vidéo 45 % »; empty when nothing is known.
QString loadSummary(const MachineLoad& load);
}
