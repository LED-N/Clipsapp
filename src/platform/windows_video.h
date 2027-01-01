#pragma once
#include "core/config.h"
#include <QImage>
#include <memory>
#include <atomic>
struct AVFrame;
namespace clipsapp {
class WindowsVideo {
public:
    WindowsVideo(const VideoSettings& settings, const std::atomic_bool& stop, bool testPattern = false);
    ~WindowsVideo();
    // Polls the frame pool without waiting. Duplicates the last image when idle.
    bool read(AVFrame* frame);
    QString warning() const;
    // No screen can be read for now: the images are black until one is back.
    bool lost() const;
    // The screen chosen is gone, and this other one is captured until it is back: « Écran 2 ». Empty otherwise.
    QString standIn() const;
    // Whether the last reading brought an image the screen had not shown yet; otherwise the previous one was given again.
    bool fresh() const;
    // The images of the screen Windows has handed over since the capture began, those passed over included.
    quint64 delivered() const;
    // QPC timestamp from the last successful WGC read. Zero for other sources.
    qint64 compositionTime100ns() const;
    bool protectContext();
    // How the screen is read, on which card and with which priority there: one line for the diagnostic.
    QString method() const;
    // The card the capture runs on, as Windows names it.
    QString adapter() const;
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
// One image of a screen or a window, pixel for pixel as it is on screen: nothing is scaled or
// converted, unlike the replay. Taken beside a replay that runs, without disturbing it.
// Small, volatile settings thumbnail. Avoid starting a new recording session per refresh.
QImage sourceThumbnail(const QString& targetId, bool cursor = false);
QImage captureScreenImage(const QString& targetId, bool cursor, QString& error);
// For the probes: reads the screen directly even where Windows could lift its border.
void forceDesktopDuplication(bool on);
}
