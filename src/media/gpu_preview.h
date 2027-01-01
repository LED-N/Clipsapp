#pragma once
#include <QImage>
#include <memory>

struct AVFrame;
struct AVBufferRef;
namespace clipsapp {
// Converts a D3D11 decoder surface on the decoder's thread. Only the small
// BGRA preview needs to cross to system memory. No native handle crosses
// into the UI, so releasing the Qt scene graph never stalls the decoder.
class GpuPreview final {
public:
    GpuPreview();
    ~GpuPreview();
    // Only for the single-use FFmpeg decoder device. Never pass a shared
    // display or capture device. Reclaim driver buffers once the reader ends.
    void attachPrivateDevice(const AVBufferRef* device);
    void trim(const AVBufferRef* device);
    bool scale(const AVFrame* frame, QRect from, QImage& to);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    bool m_unavailable=false;
};
}
