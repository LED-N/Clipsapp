#include "windows_duplication.h"
#include "core/i18n.h"
#include "windows_com.h"
#include <d3d11.h>
#include <dxgi1_5.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
namespace clipsapp {
namespace {
using Clock = std::chrono::steady_clock;
template<class T> void share(Com<T>& holder, T* object) { object->AddRef(); *holder.out() = object; }
bool sameAdapter(const LUID& first, const LUID& second) { return first.LowPart == second.LowPart && first.HighPart == second.HighPart; }
LUID adapterOf(ID3D11Device* device) {
    Com<IDXGIDevice> dxgi; check(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.out())), "Périphérique DXGI");
    Com<IDXGIAdapter> adapter; check(dxgi->GetAdapter(adapter.out()), "Carte graphique");
    DXGI_ADAPTER_DESC description; check(adapter->GetDesc(&description), "Carte graphique");
    return description.AdapterLuid;
}
D3D11_TEXTURE2D_DESC pictureDescription(UINT width, UINT height, DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC description{}; description.Width = width; description.Height = height; description.MipLevels = 1; description.ArraySize = 1;
    description.Format = format; description.SampleDesc.Count = 1; description.Usage = D3D11_USAGE_DEFAULT; description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return description;
}
// Who asks for a picture of a screen another thread is reading: only that thread may touch its device.
struct Request { void* monitor = nullptr; bool cursor = false; QImage image; bool done = false; };
std::mutex readingsMutex;
std::condition_variable readingServed;
std::vector<void*> readScreens;
std::vector<Request*> requests;
std::atomic_int requested{0};
// A screen turned on its side is handed over as the card sends it out, on its side too.
class Upright {
public:
    void turn(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* from, ID3D11Texture2D* to, D3D11_VIDEO_PROCESSOR_ROTATION rotation) {
        D3D11_TEXTURE2D_DESC input, output; from->GetDesc(&input); to->GetDesc(&output);
        if (!m_processor.p || input.Width != m_width || input.Height != m_height) {
            check(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void**>(m_video.out())), "Traitement vidéo GPU");
            check(context->QueryInterface(__uuidof(ID3D11VideoContext), reinterpret_cast<void**>(m_context.out())), "Traitement vidéo GPU");
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{}; content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            content.InputWidth = input.Width; content.InputHeight = input.Height; content.OutputWidth = output.Width; content.OutputHeight = output.Height;
            content.InputFrameRate = content.OutputFrameRate = {60, 1}; content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
            check(m_video->CreateVideoProcessorEnumerator(&content, m_enumerator.out()), "Rotation de l'écran");
            check(m_video->CreateVideoProcessor(m_enumerator.p, 0, m_processor.out()), "Rotation de l'écran");
            m_width = input.Width; m_height = input.Height;
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inputView{}; inputView.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputView{}; outputView.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        Com<ID3D11VideoProcessorInputView> source; check(m_video->CreateVideoProcessorInputView(from, m_enumerator.p, &inputView, source.out()), "Rotation de l'écran");
        Com<ID3D11VideoProcessorOutputView> target; check(m_video->CreateVideoProcessorOutputView(to, m_enumerator.p, &outputView, target.out()), "Rotation de l'écran");
        const RECT sourceRect{0, 0, LONG(input.Width), LONG(input.Height)}, targetRect{0, 0, LONG(output.Width), LONG(output.Height)};
        m_context->VideoProcessorSetStreamFrameFormat(m_processor.p, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        m_context->VideoProcessorSetStreamSourceRect(m_processor.p, 0, TRUE, &sourceRect);
        m_context->VideoProcessorSetStreamDestRect(m_processor.p, 0, TRUE, &targetRect);
        m_context->VideoProcessorSetOutputTargetRect(m_processor.p, TRUE, &targetRect);
        m_context->VideoProcessorSetStreamRotation(m_processor.p, 0, TRUE, rotation);
        m_context->VideoProcessorSetStreamAutoProcessingMode(m_processor.p, 0, FALSE);
        D3D11_VIDEO_PROCESSOR_STREAM stream{}; stream.Enable = TRUE; stream.pInputSurface = source.p;
        check(m_context->VideoProcessorBlt(m_processor.p, target.p, 0, 1, &stream), "Rotation de l'écran");
    }
    void reset() { m_processor.reset(); m_enumerator.reset(); m_context.reset(); m_video.reset(); m_width = m_height = 0; }
private:
    Com<ID3D11VideoDevice> m_video; Com<ID3D11VideoContext> m_context; Com<ID3D11VideoProcessorEnumerator> m_enumerator; Com<ID3D11VideoProcessor> m_processor;
    UINT m_width = 0, m_height = 0;
};
}
struct DesktopDuplication::Impl {
    // The largest pointer drawn; Windows makes none bigger.
    static constexpr int brushSize = 256;
    static constexpr int crossing = 3;
    HMONITOR monitor = nullptr; bool cursor = false; int testRotation = 0;
    // The device the images are wanted on, and the one of the card the screen is plugged into: the same one, most of the time.
    Com<ID3D11Device> target, device; Com<ID3D11DeviceContext> targetContext, context;
    Com<IDXGIOutputDuplication> duplication; DXGI_MODE_ROTATION rotation = DXGI_MODE_ROTATION_IDENTITY; POINT origin{};
    Com<ID3D11Texture2D> raw, desktop, composed, brush, arrived, ring[crossing];
    int firstSent = 0, sent = 0;
    ID3D11Texture2D* shown = nullptr;
    Upright upright;
    bool pointer = false; HCURSOR shape = nullptr; POINT hotSpot{}; SIZE shapeSize{};
    Clock::time_point retry;
    HRESULT duplicate(IDXGIAdapter1* adapter, IDXGIOutput* output) {
        DXGI_ADAPTER_DESC1 card; HRESULT result = adapter->GetDesc1(&card); if (FAILED(result)) return result;
        Com<ID3D11Device> candidate; Com<ID3D11DeviceContext> candidateContext;
        if (sameAdapter(card.AdapterLuid, adapterOf(target.p))) { share(candidate, target.p); share(candidateContext, targetContext.p); }
        else if (result = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, candidate.out(), nullptr, candidateContext.out()); FAILED(result)) return result;
        result = E_NOINTERFACE;
        Com<IDXGIOutput5> newest;
        if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput5), reinterpret_cast<void**>(newest.out())))) { const DXGI_FORMAT formats[]{DXGI_FORMAT_B8G8R8A8_UNORM}; result = newest->DuplicateOutput1(candidate.p, 0, 1, formats, duplication.out()); }
        if (FAILED(result) && result != E_ACCESSDENIED) {
            Com<IDXGIOutput1> older; if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(older.out())))) result = older->DuplicateOutput(candidate.p, duplication.out());
        }
        if (FAILED(result)) return result;
        std::swap(device.p, candidate.p); std::swap(context.p, candidateContext.p);
        DXGI_OUTDUPL_DESC description; duplication->GetDesc(&description); rotation = testRotation ? DXGI_MODE_ROTATION(testRotation) : description.Rotation;
        return S_OK;
    }
    // The screen is looked for on every card: Windows may show it on another than the one it is plugged into.
    HRESULT open() {
        duplication.reset(); raw.reset(); desktop.reset(); composed.reset(); brush.reset(); upright.reset(); shown = nullptr;
        for (auto& texture : ring) texture.reset();
        firstSent = sent = 0;
        Com<IDXGIFactory1> factory; HRESULT result = CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.out())); if (FAILED(result)) return result;
        result = DXGI_ERROR_NOT_FOUND;
        Com<IDXGIAdapter1> adapter;
        for (UINT card = 0; SUCCEEDED(factory->EnumAdapters1(card, adapter.out())); ++card) {
            Com<IDXGIOutput> output;
            for (UINT rank = 0; SUCCEEDED(adapter->EnumOutputs(rank, output.out())); ++rank) {
                DXGI_OUTPUT_DESC description; if (FAILED(output->GetDesc(&description)) || description.Monitor != monitor) continue;
                origin = {description.DesktopCoordinates.left, description.DesktopCoordinates.top};
                result = duplicate(adapter.p, output.p); if (FAILED(result)) continue;
                // Windows only says where the pointer is once it moves.
                POINT at{}; pointer = GetCursorPos(&at) && MonitorFromPoint(at, MONITOR_DEFAULTTONULL) == monitor;
                return result;
            }
        }
        return result;
    }
    // The picture as the screen shows it, in `desktop`.
    void take(ID3D11Texture2D* surface) {
        D3D11_TEXTURE2D_DESC source; surface->GetDesc(&source);
        const bool sideways = rotation == DXGI_MODE_ROTATION_ROTATE90 || rotation == DXGI_MODE_ROTATION_ROTATE270;
        const UINT width = sideways ? source.Height : source.Width, height = sideways ? source.Width : source.Height;
        D3D11_TEXTURE2D_DESC current{}; if (desktop.p) desktop->GetDesc(&current);
        if (!desktop.p || current.Width != width || current.Height != height || current.Format != source.Format) {
            shown = nullptr; composed.reset(); raw.reset(); arrived.reset(); upright.reset(); for (auto& texture : ring) texture.reset();
            firstSent = sent = 0;
            const auto description = pictureDescription(width, height, source.Format);
            check(device->CreateTexture2D(&description, nullptr, desktop.out()), "Image de l'écran");
        }
        if (rotation == DXGI_MODE_ROTATION_IDENTITY || rotation == DXGI_MODE_ROTATION_UNSPECIFIED) { context->CopyResource(desktop.p, surface); return; }
        if (!raw.p) { const auto description = pictureDescription(source.Width, source.Height, source.Format); check(device->CreateTexture2D(&description, nullptr, raw.out()), "Image de l'écran"); }
        context->CopyResource(raw.p, surface);
        // Windows turned the picture this far to send it out: it is turned the rest of the way back.
        upright.turn(device.p, context.p, raw.p, desktop.p, rotation == DXGI_MODE_ROTATION_ROTATE90 ? D3D11_VIDEO_PROCESSOR_ROTATION_270 : rotation == DXGI_MODE_ROTATION_ROTATE180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180 : D3D11_VIDEO_PROCESSOR_ROTATION_90);
    }
    // Windows itself draws the pointer, in all its kinds (colour, mask, inverted), on a small piece of the picture.
    void drawPointer(ID3D11Texture2D* picture) {
        CURSORINFO now{}; now.cbSize = sizeof(now);
        if (!GetCursorInfo(&now) || !(now.flags & CURSOR_SHOWING) || !now.hCursor) return;
        if (now.hCursor != shape) {
            ICONINFO icon{}; if (!GetIconInfo(now.hCursor, &icon)) return;
            BITMAP bits{}; const bool drawn = GetObjectW(icon.hbmColor ? icon.hbmColor : icon.hbmMask, sizeof(bits), &bits) != 0;
            hotSpot = {LONG(icon.xHotspot), LONG(icon.yHotspot)}; shapeSize = {bits.bmWidth, icon.hbmColor ? bits.bmHeight : bits.bmHeight / 2};
            if (icon.hbmColor) DeleteObject(icon.hbmColor);
            if (icon.hbmMask) DeleteObject(icon.hbmMask);
            if (!drawn) return;
            shape = now.hCursor;
        }
        D3D11_TEXTURE2D_DESC whole; picture->GetDesc(&whole);
        const int left = now.ptScreenPos.x - origin.x - hotSpot.x, top = now.ptScreenPos.y - origin.y - hotSpot.y;
        const int fromX = std::max(left, 0), fromY = std::max(top, 0);
        const int toX = std::min({left + int(shapeSize.cx), fromX + brushSize, int(whole.Width)}), toY = std::min({top + int(shapeSize.cy), fromY + brushSize, int(whole.Height)});
        if (toX <= fromX || toY <= fromY) return;
        if (!brush.p) {
            auto description = pictureDescription(brushSize, brushSize, DXGI_FORMAT_B8G8R8A8_UNORM); description.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
            check(device->CreateTexture2D(&description, nullptr, brush.out()), "Image du pointeur");
        }
        const D3D11_BOX under{UINT(fromX), UINT(fromY), 0, UINT(toX), UINT(toY), 1};
        context->CopySubresourceRegion(brush.p, 0, 0, 0, 0, picture, 0, &under);
        Com<IDXGISurface1> surface; check(brush->QueryInterface(__uuidof(IDXGISurface1), reinterpret_cast<void**>(surface.out())), "Image du pointeur");
        HDC canvas = nullptr; check(surface->GetDC(FALSE, &canvas), "Image du pointeur");
        DrawIconEx(canvas, left - fromX, top - fromY, now.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
        surface->ReleaseDC(nullptr);
        const D3D11_BOX drawn{0, 0, 0, UINT(toX - fromX), UINT(toY - fromY), 1};
        context->CopySubresourceRegion(picture, 0, UINT(fromX), UINT(fromY), 0, brush.p, 0, &drawn);
    }
    ID3D11Texture2D* compose(bool withCursor) {
        if (!withCursor) return desktop.p;
        if (!composed.p) { D3D11_TEXTURE2D_DESC description; desktop->GetDesc(&description); check(device->CreateTexture2D(&description, nullptr, composed.out()), "Image de l'écran"); }
        context->CopyResource(composed.p, desktop.p);
        if (pointer) drawPointer(composed.p);
        return composed.p;
    }
    // Between two cards a picture goes through the processor. A few wait their turn, so that neither card waits for the other.
    void send(ID3D11Texture2D* picture) {
        if (sent == crossing) return;
        D3D11_TEXTURE2D_DESC description; picture->GetDesc(&description);
        if (!arrived.p) { const auto wanted = pictureDescription(description.Width, description.Height, description.Format); check(target->CreateTexture2D(&wanted, nullptr, arrived.out()), "Image de l'écran"); }
        auto& slot = ring[(firstSent + sent) % crossing];
        if (!slot.p) {
            description.Usage = D3D11_USAGE_STAGING; description.BindFlags = 0; description.CPUAccessFlags = D3D11_CPU_ACCESS_READ; description.MiscFlags = 0;
            check(device->CreateTexture2D(&description, nullptr, slot.out()), "Copie entre cartes graphiques");
        }
        context->CopyResource(slot.p, picture); context->Flush(); ++sent;
    }
    bool receive() {
        // The copies were submitted to the same immediate context. If a
        // later one is ready, older ones no longer need to cross the bus.
        for (int count = sent; count > 0; --count) {
            const int index = (firstSent + count - 1) % crossing;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const HRESULT result = context->Map(ring[index].p, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (result == DXGI_ERROR_WAS_STILL_DRAWING) continue;
            check(result, "Copie entre cartes graphiques");
            targetContext->UpdateSubresource(arrived.p, 0, nullptr, mapped.pData, mapped.RowPitch, 0);
            context->Unmap(ring[index].p, 0);
            firstSent = (index + 1) % crossing; sent -= count; shown = arrived.p;
            return true;
        }
        return false;
    }
    void serve() {
        if (!requested.load(std::memory_order_relaxed) || !desktop.p) return;
        std::lock_guard lock(readingsMutex);
        for (auto* request : requests) if (request->monitor == monitor && !request->done) {
            D3D11_TEXTURE2D_DESC description; desktop->GetDesc(&description);
            request->image = textureImage(device.p, context.p, compose(request->cursor), QSize(int(description.Width), int(description.Height))); request->done = true;
        }
        readingServed.notify_all();
    }
    Step step() {
        if (!duplication.p) {
            if (Clock::now() < retry) return Step::Waiting;
            if (FAILED(open())) { retry = Clock::now() + std::chrono::milliseconds(250); return Step::Waiting; }
        }
        DXGI_OUTDUPL_FRAME_INFO frame{}; Com<IDXGIResource> resource;
        const HRESULT acquired = duplication->AcquireNextFrame(0, &frame, resource.out());
        if (acquired == DXGI_ERROR_WAIT_TIMEOUT) return device.p != target.p && receive() ? Step::Image : Step::Same;
        // The mode changed or the secure desktop came up: the reading starts again as soon as Windows allows it.
        if (FAILED(acquired)) { duplication.reset(); retry = {}; return Step::Waiting; }
        const bool moved = frame.LastMouseUpdateTime.QuadPart != 0; if (moved) pointer = frame.PointerPosition.Visible;
        // The very first picture counts even if nothing was shown since the reading began: a still screen sends no other.
        const bool fresh = frame.LastPresentTime.QuadPart != 0 || !desktop.p;
        if (fresh) { Com<ID3D11Texture2D> surface; const HRESULT got = resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(surface.out())); if (SUCCEEDED(got)) take(surface.p); duplication->ReleaseFrame(); check(got, "Image de l'écran"); }
        else duplication->ReleaseFrame();
        if (!fresh && !(cursor && moved)) return device.p != target.p && receive() ? Step::Image : Step::Same;
        auto* picture = compose(cursor);
        if (device.p == target.p) { shown = picture; return Step::Image; }
        send(picture); return receive() ? Step::Image : Step::Same;
    }
};
DesktopDuplication::DesktopDuplication(ID3D11Device* device, void* monitor, bool cursor, int testRotation) : m_impl(std::make_unique<Impl>()) {
    auto& reading = *m_impl; reading.monitor = static_cast<HMONITOR>(monitor); reading.cursor = cursor; reading.testRotation = testRotation;
    share(reading.target, device); device->GetImmediateContext(reading.targetContext.out());
    // A reading of the same screen that is just ending (a screenshot) gives way in a moment.
    HRESULT opened = reading.open();
    for (int attempt = 0; opened == E_INVALIDARG && attempt < 5; ++attempt) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); opened = reading.open(); }
    // The secure desktop is only a moment too: next() goes on trying.
    if (opened != E_ACCESSDENIED) check(opened, "Lecture directe de l'écran");
    std::lock_guard lock(readingsMutex); readScreens.push_back(monitor);
}
DesktopDuplication::~DesktopDuplication() {
    std::lock_guard lock(readingsMutex);
    if (const auto found = std::find(readScreens.begin(), readScreens.end(), static_cast<void*>(m_impl->monitor)); found != readScreens.end()) readScreens.erase(found);
}
DesktopDuplication::Step DesktopDuplication::next() { const auto step = m_impl->step(); m_impl->serve(); return step; }
ID3D11Texture2D* DesktopDuplication::image() const { return m_impl->shown; }
QImage textureImage(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture, QSize size) {
    D3D11_TEXTURE2D_DESC description; texture->GetDesc(&description);
    const UINT width = UINT(std::clamp<int>(size.width(), 1, int(description.Width))), height = UINT(std::clamp<int>(size.height(), 1, int(description.Height)));
    D3D11_TEXTURE2D_DESC staging{}; staging.Width = width; staging.Height = height; staging.MipLevels = 1; staging.ArraySize = 1; staging.Format = description.Format;
    staging.SampleDesc.Count = 1; staging.Usage = D3D11_USAGE_STAGING; staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Com<ID3D11Texture2D> readable; check(device->CreateTexture2D(&staging, nullptr, readable.out()), "Copie de l'image");
    const D3D11_BOX box{0, 0, 0, width, height, 1}; context->CopySubresourceRegion(readable.p, 0, 0, 0, 0, texture, 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{}; check(context->Map(readable.p, 0, D3D11_MAP_READ, 0, &mapped), "Lecture de l'image");
    QImage image(int(width), int(height), QImage::Format_RGB32);
    for (UINT row = 0; row < height; ++row) std::memcpy(image.scanLine(int(row)), static_cast<const uchar*>(mapped.pData) + size_t(row) * mapped.RowPitch, size_t(width) * 4);
    context->Unmap(readable.p, 0);
    return image;
}
QImage duplicatedScreenImage(void* monitor, bool cursor, QString& error) {
    {
        std::unique_lock lock(readingsMutex);
        if (std::find(readScreens.begin(), readScreens.end(), monitor) != readScreens.end()) {
            Request request; request.monitor = monitor; request.cursor = cursor;
            requests.push_back(&request); ++requested;
            const bool served = readingServed.wait_for(lock, std::chrono::seconds(2), [&] { return request.done; });
            requests.erase(std::find(requests.begin(), requests.end(), &request)); --requested;
            if (!served) error = trText("L'écran n'a pas fourni d'image à temps.");
            return request.image;
        }
    }
    try {
        Com<ID3D11Device> device; Com<ID3D11DeviceContext> context;
        check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.out(), nullptr, context.out()), "Périphérique graphique D3D11");
        DesktopDuplication reading(device.p, monitor, cursor);
        for (const auto deadline = Clock::now() + std::chrono::seconds(3); Clock::now() < deadline; std::this_thread::sleep_for(std::chrono::milliseconds(5))) {
            if (reading.next() != DesktopDuplication::Step::Image) continue;
            D3D11_TEXTURE2D_DESC description; reading.image()->GetDesc(&description);
            return textureImage(device.p, context.p, reading.image(), QSize(int(description.Width), int(description.Height)));
        }
        error = trText("Windows n'a fourni aucune image de l'écran.");
    } catch (const std::exception& failure) { error = QString::fromUtf8(failure.what()); }
    return {};
}
QRect windowOnScreen(const QRect& window, const QRect& screen) {
    const QRect seen = window.intersected(screen);
    return seen.isEmpty() ? QRect() : seen.translated(-screen.topLeft());
}
}
