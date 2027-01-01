#pragma once
#include "clip_edit.h"
#include "gpu_video.h"
#include <QImage>
#include <atomic>
#include <functional>
#include <memory>
#include <stdexcept>
namespace clipsapp {
// What the reader hands out as images. By default the whole frame, never larger than
// 1280 x 720: enough for an editing preview, and light. A presentation asks instead for
// a region of the frame fitted to a box, so that every pixel of the screen comes
// straight from the decoded picture and nothing is rescaled when it is drawn.
struct FrameOutput {
    QSize box{1280, 720};
    QRect crop;
    bool fit = false;
    bool scaleOnDevice = false;
    bool operator==(const FrameOutput& other) const { return box == other.box && crop == other.crop && fit == other.fit && scaleOnDevice == other.scaleOnDevice; }
};
// A reading stopped on purpose, met where it could not simply return: nothing is wrong with the clip.
struct ReadInterrupted : std::runtime_error { using std::runtime_error::runtime_error; };
class ClipReader {
public:
    // presentable: the images stay on the graphics card, for a window that shows them from there.
    // Where the card cannot decode the clip, they come out of memory as for any other reader.
    explicit ClipReader(const QString& path, bool hardware = true, bool audioOnly = false, bool presentable = false);
    // A one-shot picture uses one CPU decoder, no audio buffers or GPU session.
    // Audio stream descriptions are still available to the thumbnail index.
    struct Snapshot {
        // Optionally reuse pictures on the way from a keyframe to a thumbnail.
        // This observer never changes the frame returned by frameAt().
        std::function<bool(qint64)> wants;
        std::function<void(qint64,const QImage&)> keep;
    };
    ClipReader(const QString& path, Snapshot);
    ~ClipReader();
    ClipInfo info() const;
    void seek(qint64 positionMs);
    // For paused video-only reads. Returns true if playback can resume
    // in place, false if it needs a fresh seek to restore the audio.
    bool movePreview(qint64 positionMs);
    qint64 adjacentFrame(qint64 positionMs,int delta,const std::atomic_bool& stop);
    bool setAudioTracks(const QList<TrackEdit>& tracks);
    // Returns true when the output changed; images already decoded keep their former size.
    bool setFrameOutput(const FrameOutput& output);
    QSize frameSize() const;
    bool scaledOnDevice() const;
    void trimPreview();
    // Video may stop short of the other tracks (videoEndMs): large images are costly to keep,
    // compressed packets are not. Frames that end before presentMs are decoded but not converted;
    // with the sound being read too the clip is playing, and presentMs moves on with the clock meanwhile.
    void readUntil(qint64 endMs, const std::atomic_bool& stop, bool videoOnly = false, qint64 videoEndMs = -1, qint64 presentMs = -1);
    QImage frameAt(qint64 positionMs);
    // When the image frameAt() gave last starts in the clip; -1 before the first.
    qint64 frameTime() const;
    // The same for a presentable reader: the image due at that time, still on the card. Nothing
    // when this clip is decoded in memory, which direct() tells before the first image.
    GpuFrame gpuFrameAt(qint64 positionMs);
    bool direct() const;
    void mix(qint64 firstSample, int count, const QList<TrackEdit>& tracks, float* stereo);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
// Container metadata only. No video or audio decoder is opened for a sort.
ClipInfo readContainerHeader(const QString& path);
// Whether Clipsapp already compressed this file, read from its container alone: far quicker than
// opening it, for a whole library. A file that cannot be read was not.
bool compressedByClipsapp(const QString& path);
// Whether a copy of the video can start at startUs (µs from the start of the clip), read in the file
// itself: a picture the video can start on must be shown exactly there, as the index announced, and no
// picture after it may be shown before it, which would need the previous group of pictures.
bool copyStartsCleanly(const QString& path, qint64 startUs);
// The codec of its picture (« h264 », « hevc », « av1 »…), read from the container alone; empty for a file that is not a video.
QString videoCodecOf(const QString& path);
}
