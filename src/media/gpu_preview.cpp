#include "gpu_preview.h"
#ifdef Q_OS_WIN
#include "platform/windows_com.h"
#include <d3d11.h>
#include <dxgi1_3.h>
#include <cstring>
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

namespace clipsapp {
namespace {
class DeviceGuard final {
    AVD3D11VADeviceContext* hardware;
public:
    explicit DeviceGuard(AVD3D11VADeviceContext* context) : hardware(context) { hardware->lock(hardware->lock_ctx); }
    ~DeviceGuard() { hardware->unlock(hardware->lock_ctx); }
};
}
struct GpuPreview::Impl {
    Com<ID3D11Device> privateDevice;
    QSize src,dst;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    Com<ID3D11VideoProcessorEnumerator> enumerator;
    Com<ID3D11VideoProcessor> processor;
    Com<ID3D11Texture2D> output,staging;
    Com<ID3D11VideoProcessorOutputView> target;
    UINT serial=0;
    void releaseViews() {
        target.reset(); staging.reset(); output.reset();
        processor.reset(); enumerator.reset();
    }
    ~Impl() {
        // This runs once on the playback worker after FFmpeg has released
        // all frames and the codecs. It also covers clips shown at native
        // resolution, for which there was never a scaling surface.
        releaseViews();
        Com<IDXGIDevice3> dxgi;
        if (!privateDevice.p || FAILED(privateDevice->QueryInterface(IID_PPV_ARGS(dxgi.out())))) return;
        Com<ID3D11DeviceContext> context;
        privateDevice->GetImmediateContext(context.out());
        if (context.p) context->ClearState();
        dxgi->Trim();
    }
    bool prepare(AVD3D11VADeviceContext* hw,const D3D11_TEXTURE2D_DESC& in,QSize size) {
        const QSize coded(int(in.Width),int(in.Height));
        if (src==coded && format==in.Format && dst==size && target.p) return true;
        releaseViews();
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth=in.Width; content.InputHeight=in.Height;
        content.OutputWidth=UINT(size.width()); content.OutputHeight=UINT(size.height());
        content.InputFrameRate=content.OutputFrameRate={60,1};
        content.Usage=D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
        if (FAILED(hw->video_device->CreateVideoProcessorEnumerator(&content,enumerator.out())) ||
            FAILED(hw->video_device->CreateVideoProcessor(enumerator.p,0,processor.out()))) return false;
        UINT flags=0;
        if (FAILED(enumerator->CheckVideoProcessorFormat(in.Format,&flags)) || !(flags&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)) return false;
        if (FAILED(enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM,&flags)) || !(flags&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) return false;
        D3D11_TEXTURE2D_DESC surface{};
        surface.Width=content.OutputWidth; surface.Height=content.OutputHeight;
        surface.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        surface.MipLevels=surface.ArraySize=surface.SampleDesc.Count=1;
        surface.BindFlags=D3D11_BIND_RENDER_TARGET;
        if (FAILED(hw->device->CreateTexture2D(&surface,nullptr,output.out()))) return false;
        surface.BindFlags=0; surface.Usage=D3D11_USAGE_STAGING; surface.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if (FAILED(hw->device->CreateTexture2D(&surface,nullptr,staging.out()))) return false;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC view{};
        view.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(hw->video_device->CreateVideoProcessorOutputView(output.p,enumerator.p,&view,target.out()))) return false;
        src=coded; format=in.Format; dst=size; serial=0;
        return true;
    }
    bool draw(AVD3D11VADeviceContext* hw,const AVFrame* frame,QRect from,QImage& to) {
        auto* texture=reinterpret_cast<ID3D11Texture2D*>(frame->data[0]);
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        if (!prepare(hw,description,to.size())) return false;
        const LONG x=LONG(frame->crop_left)+from.x(), y=LONG(frame->crop_top)+from.y();
        if (x<0 || y<0 || x+from.width()>src.width() || y+from.height()>src.height()) return false;
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC slice{};
        slice.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        slice.Texture2D.ArraySlice=UINT(quintptr(frame->data[1]));
        Com<ID3D11VideoProcessorInputView> input;
        if (FAILED(hw->video_device->CreateVideoProcessorInputView(texture,enumerator.p,&slice,input.out()))) return false;
        auto* video=hw->video_context;
        const RECT region{x,y,x+from.width(),y+from.height()}, box{0,0,dst.width(),dst.height()};
        video->VideoProcessorSetStreamFrameFormat(processor.p,0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        video->VideoProcessorSetStreamSourceRect(processor.p,0,TRUE,&region);
        video->VideoProcessorSetStreamDestRect(processor.p,0,TRUE,&box);
        video->VideoProcessorSetOutputTargetRect(processor.p,TRUE,&box);
        video->VideoProcessorSetStreamAutoProcessingMode(processor.p,0,FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE source{},display{};
        source.YCbCr_Matrix=frame->colorspace==AVCOL_SPC_BT709 ? 1:0;
        source.Nominal_Range=frame->color_range==AVCOL_RANGE_JPEG ? 2:1;
        display.RGB_Range=0;
        video->VideoProcessorSetStreamColorSpace(processor.p,0,&source);
        video->VideoProcessorSetOutputColorSpace(processor.p,&display);
        D3D11_VIDEO_PROCESSOR_STREAM stream{}; stream.Enable=TRUE; stream.pInputSurface=input.p;
        if (FAILED(video->VideoProcessorBlt(processor.p,target.p,serial++,1,&stream))) return false;
        auto* gpu=hw->device_context;
        gpu->CopyResource(staging.p,output.p);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(gpu->Map(staging.p,0,D3D11_MAP_READ,0,&mapped))) return false;
        const auto* base=static_cast<const uchar*>(mapped.pData);
        const size_t stride=size_t(dst.width())*4;
        for (int line=0;line<dst.height();++line)
            std::memcpy(to.scanLine(line),base+size_t(line)*mapped.RowPitch,stride);
        gpu->Unmap(staging.p,0);
        return true;
    }
};
GpuPreview::GpuPreview() : m_unavailable(qEnvironmentVariableIsSet("CLIPSAPP_NO_GPU_VIDEO")) {}
GpuPreview::~GpuPreview()=default;
void GpuPreview::attachPrivateDevice(const AVBufferRef* device) {
    if (!device || m_impl) return;
    const auto* context=reinterpret_cast<const AVHWDeviceContext*>(device->data);
    if (!context || context->type!=AV_HWDEVICE_TYPE_D3D11VA) return;
    const auto* hw=static_cast<const AVD3D11VADeviceContext*>(context->hwctx);
    if (!hw || !hw->device) return;
    m_impl=std::make_unique<Impl>();
    m_impl->privateDevice.p=hw->device;
    m_impl->privateDevice->AddRef();
}
void GpuPreview::trim(const AVBufferRef* device) {
    if (!device || !m_impl || !m_impl->privateDevice.p) return;
    const auto* context=reinterpret_cast<const AVHWDeviceContext*>(device->data);
    if (!context || context->type!=AV_HWDEVICE_TYPE_D3D11VA) return;
    auto* hw=static_cast<AVD3D11VADeviceContext*>(context->hwctx);
    if (!hw || hw->device!=m_impl->privateDevice.p || !hw->lock || !hw->unlock) return;
    DeviceGuard guard(hw);
    m_impl->releaseViews();
    Com<IDXGIDevice3> dxgi;
    if (SUCCEEDED(hw->device->QueryInterface(IID_PPV_ARGS(dxgi.out())))) dxgi->Trim();
}
bool GpuPreview::scale(const AVFrame* frame,QRect from,QImage& to) {
    if (m_unavailable || !frame || !frame->hw_frames_ctx || !frame->data[0] || frame->format!=AV_PIX_FMT_D3D11 ||
        to.isNull() || to.format()!=QImage::Format_RGB32 || (frame->flags&AV_FRAME_FLAG_INTERLACED) ||
        (frame->colorspace!=AVCOL_SPC_BT709 && frame->colorspace!=AVCOL_SPC_UNSPECIFIED &&
         frame->colorspace!=AVCOL_SPC_SMPTE170M && frame->colorspace!=AVCOL_SPC_BT470BG)) return false;
    auto* frames=reinterpret_cast<const AVHWFramesContext*>(frame->hw_frames_ctx->data);
    if (!frames || !frames->device_ctx || frames->device_ctx->type!=AV_HWDEVICE_TYPE_D3D11VA) return false;
    auto* hw=static_cast<AVD3D11VADeviceContext*>(frames->device_ctx->hwctx);
    if (!hw || !hw->device || !hw->device_context || !hw->video_device || !hw->video_context || !hw->lock || !hw->unlock) return false;
    if (!m_impl || m_impl->privateDevice.p!=hw->device) return false;
    DeviceGuard guard(hw);
    if (m_impl->draw(hw,frame,from,to)) return true;
    // A device without a compatible video processor stays on the regular
    // FFmpeg path. This flag belongs only to this reader.
    m_impl->releaseViews(); m_unavailable=true;
    return false;
}
}
#else
namespace clipsapp {
struct GpuPreview::Impl {};
GpuPreview::GpuPreview()=default;
GpuPreview::~GpuPreview()=default;
void GpuPreview::attachPrivateDevice(const AVBufferRef*) {}
void GpuPreview::trim(const AVBufferRef*) {}
bool GpuPreview::scale(const AVFrame*,QRect,QImage&) { return false; }
}
#endif
