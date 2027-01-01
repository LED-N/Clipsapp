#include "windows_video.h"
#include "core/i18n.h"
#include <vector>
#include "windows_audio.h"
#include "windows_capture_abi.h"
#include "windows_com.h"
#include "windows_duplication.h"
#include "windows_monitors.h"
#include <d3d11.h>
#include <d3d11_4.h>
#include <dwmapi.h>
#include <roapi.h>
#include <winstring.h>
#include <QImage>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*, IInspectable**);
}
namespace clipsapp {
namespace {
std::atomic_bool duplicationForced{false};
// The frame of a window as it shows on the screen, its invisible margins left out.
QRect windowFrame(HWND window) {
    RECT frame{}; if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) && !GetWindowRect(window, &frame)) return {};
    return QRect(frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top);
}
QRect monitorArea(HMONITOR monitor) {
    MONITORINFO info{}; info.cbSize = sizeof(info); if (!GetMonitorInfoW(monitor, &info)) return {};
    return QRect(info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top);
}
// A game that keeps the card at 100 % makes everything else wait its turn there, the conversion and the
// encoding of each image included. Windows lets a program ask to go before the others; it may refuse
// to a program without the right to. Real time is not asked for. Says what was obtained.
using SetGraphicsClass = LONG (WINAPI*)(HANDLE, int);
SetGraphicsClass graphicsClassSetter() {
    const HMODULE library = LoadLibraryW(L"gdi32.dll");
    return library ? reinterpret_cast<SetGraphicsClass>(reinterpret_cast<void*>(GetProcAddress(library, "D3DKMTSetProcessSchedulingPriorityClass"))) : nullptr;
}
QString raiseGraphicsPriority(IDXGIDevice* device) {
    QStringList got;
    // 4: high, 3: above normal, 2: normal (D3DKMT_SCHEDULINGPRIORITYCLASS).
    if (const auto set = graphicsClassSetter()) got << (set(GetCurrentProcess(), 4) == 0 ? trText("haute pour Clipsapp") : set(GetCurrentProcess(), 3) == 0 ? trText("supérieure à la normale pour Clipsapp") : trText("refusée à Clipsapp par Windows"));
    got << (SUCCEEDED(device->SetGPUThreadPriority(7)) ? trText("la plus haute pour le fil de capture") : trText("refusée au fil de capture"));
    return got.join(QStringLiteral(", "));
}
void restoreGraphicsPriority() { if (const auto set = graphicsClassSetter()) set(GetCurrentProcess(), 2); }
// The screens of Windows, listed once a second by a thread of its own. On some machines the question
// is slow enough to cost an image: the capture thread only takes the last answer, when there is a new one.
class ScreenWatch {
public:
    ScreenWatch() : m_thread([this] {
        std::unique_lock lock(m_mutex);
        while (!m_wake.wait_for(lock, std::chrono::seconds(1), [this] { return m_stopping; })) { lock.unlock(); auto screens = windowsMonitors(); lock.lock(); m_screens = std::move(screens); m_fresh = true; }
    }) {}
    ~ScreenWatch() { { std::lock_guard lock(m_mutex); m_stopping = true; } m_wake.notify_all(); m_thread.join(); }
    bool take(QList<WindowsMonitor>& screens) { std::lock_guard lock(m_mutex); if (!std::exchange(m_fresh, false)) return false; screens = m_screens; return true; }
private:
    std::mutex m_mutex; std::condition_variable m_wake; bool m_stopping = false, m_fresh = false; QList<WindowsMonitor> m_screens;
    // Last: it starts on the members above.
    std::thread m_thread;
};
void close(IUnknown* object) { if (object) { Com<wgc::Closable> closable; if (SUCCEEDED(object->QueryInterface(wgc::closableId, reinterpret_cast<void**>(closable.out())))) closable->Close(); } }
void factory(const wchar_t* name, REFIID id, void** output) {
    HSTRING string; check(WindowsCreateString(name, UINT32(wcslen(name)), &string), "Nom de la capture");
    const HRESULT result = RoGetActivationFactory(string, id, output); WindowsDeleteString(string); check(result, "API Windows Graphics Capture");
}
bool disableBorder(wgc::Session* session, const std::atomic_bool& stop) {
    try {
        Com<wgc::Border> border;
        check(session->QueryInterface(wgc::borderId, reinterpret_cast<void**>(border.out())), "Réglage de la bordure Windows");
        Com<wgc::AccessFactory> access;
        factory(L"Windows.Graphics.Capture.GraphicsCaptureAccess", wgc::accessFactoryId, reinterpret_cast<void**>(access.out()));
        Com<wgc::AccessOperation> operation;
        check(access->Request(0 /* Borderless */, operation.out()), "Autorisation de capture sans bordure");
        Com<wgc::AsyncInfo> info;
        check(operation->QueryInterface(wgc::asyncInfoId, reinterpret_cast<void**>(info.out())), "Autorisation Windows");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        INT32 state = 0;
        do {
            check(info->Status(&state), "État de l'autorisation Windows");
            if (state != 0) break;
            if (stop || std::chrono::steady_clock::now() >= deadline) { info->Cancel(); return false; }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (true);
        if (state != 1 /* Completed */) return false;
        INT32 permission = 0;
        check(operation->Results(&permission), "Résultat de l'autorisation Windows");
        check(border->Set(false), "Désactivation de la bordure Windows");
        boolean required = true; check(border->Get(&required), "État de la bordure Windows");
        return permission == 4 /* AppCapabilityAccessStatus.Allowed */ && !required;
    } catch (const std::exception&) { return false; }
}
}
struct WindowsVideo::Impl {
    VideoSettings settings;
    QString warning;
    bool apartment = false;
    HWND window = nullptr;
    HMONITOR monitor = nullptr;
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> context;
    Com<ID3D11VideoDevice> videoDevice;
    Com<ID3D11VideoContext> videoContext;
    Com<IInspectable> winrtDevice;
    Com<wgc::Item> item;
    Com<wgc::Pool> pool;
    Com<ID3D11Texture2D> pattern;
    quint64 patternStep = 0;
    Com<wgc::Session> session;
    // Where Windows Graphics Capture cannot go without its border, the screen is read directly.
    std::unique_ptr<DesktopDuplication> duplication;
    bool duplicating = false; QRect shownArea;
    Com<ID3D11VideoProcessorEnumerator> enumerator;
    Com<ID3D11VideoProcessor> processor;
    AVBufferRef* hardware = nullptr;
    AVBufferRef* frames = nullptr;
    AVFrame* last = av_frame_alloc();
    // Shown while the screen captured is gone, until it comes back.
    AVFrame* black = av_frame_alloc();
    int inputWidth = 0, inputHeight = 0;
    wgc::Size poolSize{};
    // The images of the screen that may wait between two readings: those of one image of the clip.
    static constexpr int poolImages = 3;
    bool paceSaid = false;
    const std::atomic_bool* stopping = nullptr;
    // "lost": no screen can be read, the images are black. "standIn": the screen read in place of the one chosen.
    bool screen = false, lost = false; QString topology, standIn, said; std::chrono::steady_clock::time_point nextCheck, refusedUntil;
    // The screens are asked for at once after a reading that failed; otherwise the watch says when they were looked at again.
    std::unique_ptr<ScreenWatch> watch; bool urgent = false;
    // For the diagnostic: the card of the capture, the priority obtained there, the pace asked of Windows, what it delivered.
    QString adapterName, graphicsPriority; INT64 interval = 0; quint64 delivered = 0; bool fresh = false, prioritised = false;
    INT64 compositionTime = 0;
    ~Impl() {
        watch.reset(); if (prioritised) restoreGraphicsPriority();
        closeSession(); winrtDevice.reset();
        av_frame_free(&last); av_frame_free(&black); av_buffer_unref(&frames); av_buffer_unref(&hardware);
        processor.reset(); enumerator.reset(); videoContext.reset(); videoDevice.reset(); context.reset(); device.reset();
        if (apartment) RoUninitialize();
    }
    void setup(const std::atomic_bool& stop, bool testPattern) {
        stopping = &stop;
        check(RoInitialize(RO_INIT_MULTITHREADED), "Initialisation de la capture"); apartment = true;
        screen = settings.targetId.startsWith(QLatin1String("screen:"));
        if (!testPattern && !screen) window = reinterpret_cast<HWND>(quintptr(windowsVideoOptions(settings.targetId).mid(5).toULongLong()));
        check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                               nullptr, 0, D3D11_SDK_VERSION, device.out(), nullptr, context.out()), "Périphérique graphique D3D11");
        check(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void**>(videoDevice.out())), "Redimensionnement GPU");
        check(context->QueryInterface(__uuidof(ID3D11VideoContext), reinterpret_cast<void**>(videoContext.out())), "Traitement vidéo GPU");
        Com<IDXGIDevice> dxgi; check(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.out())), "Périphérique DXGI");
        check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.p, winrtDevice.out()), "Périphérique de capture");
        Com<IDXGIAdapter> adapter; DXGI_ADAPTER_DESC card{};
        if (SUCCEEDED(dxgi->GetAdapter(adapter.out())) && SUCCEEDED(adapter->GetDesc(&card))) adapterName = QString::fromWCharArray(card.Description);
        if (qEnvironmentVariableIsSet("CLIPSAPP_PERF_NORMAL_GPU"))
            graphicsPriority = trText("normale (essai)");
        else { graphicsPriority = raiseGraphicsPriority(dxgi.p); prioritised = true; }
        qInfo(qUtf8Printable(trText("Capture : carte %s ; priorité sur la carte : %s.")), qUtf8Printable(adapterName), qUtf8Printable(graphicsPriority));
        if (testPattern) {
            // Generated input for the hardware probe. Never open a capture session.
            screen = false; window = nullptr;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = UINT(settings.width + 256); desc.Height = UINT(settings.height);
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            std::vector<UINT> pixels(size_t(desc.Width) * desc.Height);
            for (UINT y = 0; y < desc.Height; ++y) for (UINT x = 0; x < desc.Width; ++x)
                pixels[size_t(y) * desc.Width + x] = 0xff000000u | ((x * 3u ^ y * 7u) & 255u) | ((x & 255u) << 8) | ((y & 255u) << 16);
            D3D11_SUBRESOURCE_DATA data{pixels.data(), desc.Width * 4, 0};
            check(device->CreateTexture2D(&desc, &data, pattern.out()), "Mire D3D11");
        } else if (!screen) openSession(stop);
        else {
            // A screen not there yet (off, asleep, still waking with the session) is waited for as one that
            // went away: another screen stands in for it, and without any the capture starts on black.
            const auto monitors = windowsMonitors(); const auto failure = show(monitors, false);
            // Screens are there and none can be read: what the first one answered is the error of the capture.
            if (lost && !failure.isEmpty()) throw std::runtime_error(failure.toStdString());
            topology = screens(monitors);
        }
        hardware = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA); if (!hardware) throw std::bad_alloc();
        auto* hardwareContext = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(hardware->data)->hwctx);
        device->AddRef(); hardwareContext->device = device.p;
        if (av_hwdevice_ctx_init(hardware) < 0) throw std::runtime_error(trText("Contexte d'encodage D3D11 indisponible.").toStdString());
        frames = av_hwframe_ctx_alloc(hardware); if (!frames) throw std::bad_alloc();
        auto* frameContext = reinterpret_cast<AVHWFramesContext*>(frames->data);
        frameContext->format = AV_PIX_FMT_D3D11; frameContext->sw_format = AV_PIX_FMT_NV12;
        frameContext->width = settings.width; frameContext->height = settings.height;
        // Dynamic textures are reused by the AVBufferPool; no large fixed pool.
        frameContext->initial_pool_size = 0;
        reinterpret_cast<AVD3D11VAFramesContext*>(frameContext->hwctx)->BindFlags = D3D11_BIND_RENDER_TARGET;
        if (av_hwframe_ctx_init(frames) < 0) throw std::runtime_error(trText("Buffer d'encodage GPU indisponible.").toStdString());
        if (!lost && session.p) check(session->Start(), "Démarrage de Windows Graphics Capture");
        if (screen) watch = std::make_unique<ScreenWatch>();
    }
    // Reads the screen directly from now on. Windows keeps its border if that cannot be done here.
    bool duplicateInstead() {
        try {
            const HMONITOR screenShown = window ? MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) : monitor;
            auto reading = std::make_unique<DesktopDuplication>(device.p, screenShown, settings.captureCursor);
            closeSession(); monitor = screenShown; duplication = std::move(reading); duplicating = true; warning.clear();
            qInfo("%s", qUtf8Printable(trText("Capture : Windows ne peut pas retirer sa bordure ici, l'écran est lu directement.")));
            return true;
        } catch (const std::exception& failure) { qWarning(qUtf8Printable(trText("Capture : lecture directe de l'écran impossible, la bordure de Windows reste : %s")), failure.what()); return false; }
    }
    // Follows the window from screen to screen, and says which part of its screen it covers. Reduced or
    // out of sight, it has nothing to show: its last image stays.
    bool windowArea(QRect& area) {
        if (IsIconic(window)) return false;
        const HMONITOR now = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (now != monitor) {
            if (std::chrono::steady_clock::now() < nextCheck) return false;
            nextCheck = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            try { duplication = std::make_unique<DesktopDuplication>(device.p, now, settings.captureCursor); monitor = now; }
            catch (const std::exception& failure) { qWarning(qUtf8Printable(trText("Capture : la fenêtre a changé d'écran, lecture impossible : %s")), failure.what()); return false; }
        }
        area = windowOnScreen(windowFrame(window), monitorArea(monitor));
        return !area.isEmpty();
    }
    void readDuplicated(AVFrame* output) {
        QRect area; if (window && !windowArea(area)) return;
        const auto step = duplication->next(); auto* picture = duplication->image();
        if (!picture || (step != DesktopDuplication::Step::Image && area == shownArea)) return;
        D3D11_TEXTURE2D_DESC description; picture->GetDesc(&description);
        scale(picture, window ? area : QRect(0, 0, int(description.Width), int(description.Height)), output); shownArea = area;
        if (step == DesktopDuplication::Step::Image) { ++delivered; fresh = true; }
        av_frame_unref(last); if (av_frame_ref(last, output) < 0) throw std::bad_alloc();
    }
    // The source in Windows Graphics Capture: its item, its pool and its session. A screen that comes back
    // is given new ones on the same device: its images keep going to the same encoder.
    void openSession(const std::atomic_bool& stop) {
        if (duplicating) { duplication = std::make_unique<DesktopDuplication>(device.p, monitor, settings.captureCursor); return; }
        Com<wgc::ItemFactory> itemFactory; factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", wgc::itemFactoryId, reinterpret_cast<void**>(itemFactory.out()));
        if (window) check(itemFactory->ForWindow(window, wgc::itemId, reinterpret_cast<void**>(item.out())), "Capture de la fenêtre");
        else check(itemFactory->ForMonitor(monitor, wgc::itemId, reinterpret_cast<void**>(item.out())), "Capture du moniteur");
        check(item->GetSize(&poolSize), "Dimensions de la source");
        Com<wgc::PoolFactory> poolFactory; factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", wgc::poolFactoryId, reinterpret_cast<void**>(poolFactory.out()));
        check(poolFactory->Create(winrtDevice.p, 87 /* B8G8R8A8_UNORM */, poolImages, poolSize, pool.out()), "Buffer de capture GPU");
        check(pool->CreateSession(item.p, session.out()), "Session de capture");
        // Since Windows 11 24H2 a session hands over one image every 16 ms at most unless told otherwise:
        // on a 144 Hz screen that is 48 images per second, and a clip at 60 shows one image in five twice.
        // Up to three per image of the clip are asked for, and the newest is the one kept (read).
        Com<wgc::UpdateInterval> pace;
        if (SUCCEEDED(session->QueryInterface(wgc::updateIntervalId, reinterpret_cast<void**>(pace.out())))) {
            // The slower input interval is opt-in until validated on high refresh displays.
            const int divisor = qEnvironmentVariableIsSet("CLIPSAPP_PERF_HALF_INTERVAL") ? 2 : 3;
            const INT64 wanted = std::max<INT64>(10000, 10000000 / std::max(1, settings.fps) / divisor); INT64 usual = 0; pace->Get(&usual);
            const bool set = SUCCEEDED(pace->Set(wanted)); interval = set ? wanted : usual;
            if (!std::exchange(paceSaid, true)) qInfo(qUtf8Printable(trText("Capture : Windows livrait une image toutes les %.1f ms au plus ; %s.")), usual / 10000.0, set ? qUtf8Printable(trText("%1 ms demandées").arg(wanted / 10000.0, 0, 'f', 1)) : qUtf8Printable(trText("ce rythme n'a pas pu être changé")));
        }
        Com<wgc::Cursor> cursor;
        check(session->QueryInterface(wgc::cursorId, reinterpret_cast<void**>(cursor.out())), "Réglage du curseur");
        check(cursor->Set(settings.captureCursor), "Capture du curseur");
        warning.clear();
        if ((duplicationForced || !disableBorder(session.p, stop)) && !duplicateInstead()) warning = trText("Windows n'a pas autorisé la capture sans bordure. La bordure jaune peut rester visible.");
    }
    void closeSession() { duplication.reset(); close(session.p); close(pool.p); session.reset(); pool.reset(); item.reset(); }
    // How the screens are laid out now: a screen put back may keep its handle, but not its session.
    static QString screens(const QList<WindowsMonitor>& monitors) {
        QStringList parts; for (const auto& screen : monitors) parts << QStringLiteral("%1|%2|%3,%4,%5,%6").arg(screen.device, screen.path).arg(screen.area.x()).arg(screen.area.y()).arg(screen.area.width()).arg(screen.area.height());
        return parts.join(QLatin1Char(';'));
    }
    // The screens that may be shown now, best first. One that is there but refused to be read is only tried
    // again every ten seconds while another stands in for it: each try interrupts the one being read.
    QList<WindowsMonitor> candidates(const QList<WindowsMonitor>& monitors, const std::optional<WindowsMonitor>& chosen) const {
        auto list = captureCandidates(settings.targetId, monitors);
        if (chosen && list.size() > 1 && std::chrono::steady_clock::now() < refusedUntil) list.removeFirst();
        return list;
    }
    // Reads the screen chosen, or the first of the others that can be read while it cannot: the capture
    // always shows something, and black only when no screen is left. Returns why the first one tried refused.
    QString show(const QList<WindowsMonitor>& monitors, bool start) {
        const auto chosen = findMonitor(settings.targetId, monitors); QString failure, replacement; lost = true;
        for (const auto& candidate : candidates(monitors, chosen)) {
            const bool own = chosen && candidate.handle == chosen->handle; monitor = static_cast<HMONITOR>(candidate.handle);
            try {
                const std::atomic_bool never{false}; openSession(stopping ? *stopping : never);
                if (start && session.p) check(session->Start(), "Démarrage de Windows Graphics Capture");
                lost = false; if (!own) replacement = monitorName(candidate);
                break;
            } catch (const std::exception& error) {
                closeSession(); if (failure.isEmpty()) failure = QString::fromUtf8(error.what());
                if (own) refusedUntil = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            }
        }
        // Said once per change, not once per try: which screen the clips show from now on.
        standIn = replacement; const QString state = lost ? QStringLiteral("-") : replacement;
        if (state != std::exchange(said, state)) {
            const auto why = chosen ? trText("ne peut pas être lu") : trText("est absent");
            if (lost) qWarning(qUtf8Printable(trText("Capture : l'écran choisi %s et aucun autre ne le remplace, image noire jusqu'à son retour.")), qUtf8Printable(why));
            else if (!replacement.isEmpty()) qWarning(qUtf8Printable(trText("Capture : l'écran choisi %s, la capture continue sur %s jusqu'à son retour.")), qUtf8Printable(why), qUtf8Printable(replacement));
            else qInfo("%s", qUtf8Printable(trText("Capture : écran retrouvé, la capture reprend sur lui.")));
        }
        return failure;
    }
    // Once a second, the screens are looked at again, by the watch. The one chosen gone, another stands in for it; back,
    // under its handle or another, the capture returns to it and starts again from where it is now.
    void follow() {
        QList<WindowsMonitor> monitors;
        if (std::exchange(urgent, false)) monitors = windowsMonitors(); else if (!watch || !watch->take(monitors)) return;
        const auto arrangement = screens(monitors);
        const auto best = candidates(monitors, findMonitor(settings.targetId, monitors));
        if (!lost && !best.isEmpty() && static_cast<HMONITOR>(best.first().handle) == monitor && arrangement == topology) return;
        // A screen put back may keep its handle, but not its session: it is opened again whatever moved.
        topology = arrangement; closeSession(); show(monitors, true);
    }
    // Black, at the size the clip is encoded: the two planes of one image cleared once, then shared.
    bool blank(AVFrame* output) {
        if (!black->buf[0]) {
            if (av_hwframe_get_buffer(frames, black, 0) < 0) return false;
            auto* texture = reinterpret_cast<ID3D11Texture2D*>(black->data[0]); const UINT slice = UINT(quintptr(black->data[1])); D3D11_TEXTURE2D_DESC description; texture->GetDesc(&description);
            const auto clear = [&](DXGI_FORMAT format, const float* value) {
                D3D11_RENDER_TARGET_VIEW_DESC view{}; view.Format = format;
                if (description.ArraySize > 1) { view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; view.Texture2DArray.FirstArraySlice = slice; view.Texture2DArray.ArraySize = 1; }
                else view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                Com<ID3D11RenderTargetView> target; if (FAILED(device->CreateRenderTargetView(texture, &view, target.out()))) return false;
                context->ClearRenderTargetView(target.p, value); return true;
            };
            const float luma[4]{16 / 255.f, 0, 0, 1}, chroma[4]{128 / 255.f, 128 / 255.f, 0, 1};
            if (!clear(DXGI_FORMAT_R8_UNORM, luma) || !clear(DXGI_FORMAT_R8G8_UNORM, chroma)) { av_frame_unref(black); return false; }
            context->Flush();
            black->sample_aspect_ratio = {1, 1}; black->color_primaries = AVCOL_PRI_BT709; black->color_trc = AVCOL_TRC_BT709; black->colorspace = AVCOL_SPC_BT709; black->color_range = AVCOL_RANGE_MPEG;
        }
        return av_frame_ref(output, black) >= 0;
    }
    // `area`: the part of the input that makes the image.
    void scale(ID3D11Texture2D* input, const QRect& area, AVFrame* output) {
        D3D11_TEXTURE2D_DESC inputDesc; input->GetDesc(&inputDesc);
        if (int(inputDesc.Width) != inputWidth || int(inputDesc.Height) != inputHeight) {
            inputWidth = int(inputDesc.Width); inputHeight = int(inputDesc.Height);
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC description{};
            description.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE; description.InputWidth = inputDesc.Width; description.InputHeight = inputDesc.Height;
            description.OutputWidth = UINT(settings.width); description.OutputHeight = UINT(settings.height);
            description.InputFrameRate = description.OutputFrameRate = {UINT(settings.fps), 1}; description.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
            check(videoDevice->CreateVideoProcessorEnumerator(&description, enumerator.out()), "Dimensions du traitement GPU");
            check(videoDevice->CreateVideoProcessor(enumerator.p, 0, processor.out()), "Processeur vidéo GPU");
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inputViewDesc{}; inputViewDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        Com<ID3D11VideoProcessorInputView> inputView;
        check(videoDevice->CreateVideoProcessorInputView(input, enumerator.p, &inputViewDesc, inputView.out()), "Lecture de la texture capturée");
        if (output->buf[0]) av_frame_unref(output);
        if (av_hwframe_get_buffer(frames, output, 0) < 0) throw std::runtime_error(trText("Allocation de l'image GPU impossible.").toStdString());
        auto* texture = reinterpret_cast<ID3D11Texture2D*>(output->data[0]); D3D11_TEXTURE2D_DESC outputDesc; texture->GetDesc(&outputDesc);
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outputViewDesc{};
        if (outputDesc.ArraySize > 1) { outputViewDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2DARRAY; outputViewDesc.Texture2DArray.ArraySize = 1; outputViewDesc.Texture2DArray.FirstArraySlice = UINT(quintptr(output->data[1])); }
        else outputViewDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        Com<ID3D11VideoProcessorOutputView> outputView;
        check(videoDevice->CreateVideoProcessorOutputView(texture, enumerator.p, &outputViewDesc, outputView.out()), "Écriture de la texture d'encodage");
        const int left = std::clamp(area.x(), 0, inputWidth - 1), top = std::clamp(area.y(), 0, inputHeight - 1);
        const int width = std::clamp(area.width(), 1, inputWidth - left), height = std::clamp(area.height(), 1, inputHeight - top);
        const double ratio = std::min(settings.width / double(width), settings.height / double(height));
        const int outWidth = std::max(2, int(width * ratio) & ~1), outHeight = std::max(2, int(height * ratio) & ~1);
        const int x = ((settings.width - outWidth) / 2) & ~1, y = ((settings.height - outHeight) / 2) & ~1;
        const RECT sourceRect{left, top, left + width, top + height}, destinationRect{x, y, x + outWidth, y + outHeight}, targetRect{0, 0, settings.width, settings.height};
        videoContext->VideoProcessorSetStreamFrameFormat(processor.p, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        videoContext->VideoProcessorSetStreamSourceRect(processor.p, 0, TRUE, &sourceRect);
        videoContext->VideoProcessorSetStreamDestRect(processor.p, 0, TRUE, &destinationRect);
        videoContext->VideoProcessorSetOutputTargetRect(processor.p, TRUE, &targetRect);
        D3D11_VIDEO_COLOR background{}; background.RGBA.A = 1; videoContext->VideoProcessorSetOutputBackgroundColor(processor.p, FALSE, &background);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE inputSpace{}, outputSpace{};
        inputSpace.RGB_Range = 0; outputSpace.YCbCr_Matrix = 1; outputSpace.Nominal_Range = 1; // BT.709, studio range.
        videoContext->VideoProcessorSetStreamColorSpace(processor.p, 0, &inputSpace);
        videoContext->VideoProcessorSetOutputColorSpace(processor.p, &outputSpace);
        videoContext->VideoProcessorSetStreamAutoProcessingMode(processor.p, 0, FALSE);
        D3D11_VIDEO_PROCESSOR_STREAM stream{}; stream.Enable = TRUE; stream.pInputSurface = inputView.p;
        check(videoContext->VideoProcessorBlt(processor.p, outputView.p, 0, 1, &stream), "Redimensionnement et conversion GPU");
        context->Flush();
        output->sample_aspect_ratio = {1, 1}; output->color_primaries = AVCOL_PRI_BT709; output->color_trc = AVCOL_TRC_BT709; output->colorspace = AVCOL_SPC_BT709; output->color_range = AVCOL_RANGE_MPEG;
    }
};
WindowsVideo::WindowsVideo(const VideoSettings& settings, const std::atomic_bool& stop, bool testPattern) : m_impl(std::make_unique<Impl>()) { m_impl->settings = settings; m_impl->setup(stop, testPattern); }
WindowsVideo::~WindowsVideo() = default;
QString WindowsVideo::warning() const { return m_impl->warning; }
bool WindowsVideo::lost() const { return m_impl->lost; }
QString WindowsVideo::standIn() const { return m_impl->standIn; }
bool WindowsVideo::fresh() const { return m_impl->fresh; }
quint64 WindowsVideo::delivered() const { return m_impl->delivered; }
qint64 WindowsVideo::compositionTime100ns() const { return m_impl->compositionTime; }
bool WindowsVideo::protectContext() {
    Com<ID3D11Multithread> guard;
    if (FAILED(m_impl->context->QueryInterface(__uuidof(ID3D11Multithread), reinterpret_cast<void**>(guard.out())))) return false;
    guard->SetMultithreadProtected(TRUE);
    return guard->GetMultithreadProtected();
}
QString WindowsVideo::adapter() const { return m_impl->adapterName; }
QString WindowsVideo::method() const {
    const auto& capture = *m_impl; QStringList parts;
    if (capture.pattern.p) return trText("Mire générée sur D3D11");
    if (capture.duplicating) parts << trText("lecture directe de l'écran (DXGI)");
    else parts << QStringLiteral("Windows Graphics Capture") + (capture.interval > 0 ? trText(", une image toutes les %1 ms au plus").arg(QString::number(capture.interval / 10000.0, 'f', 1).replace('.', englishUi() ? '.' : ',')) : QString());
    parts << (capture.window ? trText("d'une fenêtre") : capture.lost ? trText("aucun écran lisible") : capture.standIn.isEmpty() ? trText("de l'écran choisi") : trText("de %1, à la place de l'écran choisi").arg(capture.standIn));
    if (!capture.warning.isEmpty()) parts << trText("bordure de Windows visible");
    return trText("%1, sur %2 ; priorité sur la carte : %3").arg(parts.join(QStringLiteral(", ")), capture.adapterName.isEmpty() ? trText("une carte inconnue") : capture.adapterName, capture.graphicsPriority);
}
bool WindowsVideo::read(AVFrame* output) {
    auto& capture = *m_impl;
    if (capture.pattern.p) {
        const auto& v = capture.settings;
        if (v.targetId == "synthetic120" && ++capture.patternStep % 6 == 0 && output->buf[0]) {
            capture.fresh = false;
            return true;
        }
        capture.scale(capture.pattern.p, QRect(int((capture.delivered++ * 4) % 256), 0, v.width, v.height), output);
        capture.fresh = true;
        return true;
    }
    if (capture.window && !IsWindow(capture.window)) throw std::runtime_error(trText("La fenêtre capturée a été fermée. La capture est arrêtée et le buffer vidé.").toStdString());
    // A screen comes and goes: while it is gone the capture shows black, and it starts again when it is back.
    if (capture.screen) capture.follow();
    capture.fresh = false;
    capture.compositionTime = 0;
    // An unchanged desktop needs no new AVFrame references. Only reuse
    // the same D3D texture and slice, never a fallback black frame.
    if (output->buf[0] && (!capture.last->buf[0] || output->data[0] != capture.last->data[0] ||
                           output->data[1] != capture.last->data[1])) av_frame_unref(output);
    // The screen may have shown several images since the last reading: the newest is the one of this
    // instant. Taking the oldest instead would show each image late, and unevenly.
    Com<wgc::Frame> frame;
    if (capture.duplication) capture.readDuplicated(output);
    else for (int waiting = 0; !capture.lost && waiting < 2 * Impl::poolImages; ++waiting) {
        Com<wgc::Frame> newer;
        if (const HRESULT next = capture.pool->Next(newer.out()); FAILED(next)) {
            if (frame.p) { close(frame.p); frame.reset(); }
            if (!capture.screen) check(next, "Lecture de la capture");
            capture.lost = true; capture.closeSession(); capture.urgent = true; break;
        }
        if (!newer.p) break;
        ++capture.delivered;
        if (frame.p) close(frame.p);
        frame.reset(); std::swap(frame.p, newer.p);
    }
    if (capture.lost) { av_frame_unref(output); if (capture.blank(output)) return true; }
    else if (frame.p) {
        Com<IInspectable> surface; Com<wgc::DxgiAccess> access; Com<ID3D11Texture2D> texture;
        wgc::Size size{}; check(frame->ContentSize(&size), "Dimensions de l'image");
        check(frame->Surface(surface.out()), "Surface capturée");
        check(surface->QueryInterface(wgc::dxgiAccessId, reinterpret_cast<void**>(access.out())), "Accès à la texture");
        check(access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(texture.out())), "Texture de capture");
        if (size.width > 0 && size.height > 0) {
            if (FAILED(frame->Time(&capture.compositionTime))) capture.compositionTime = 0;
            capture.scale(texture.p, QRect(0, 0, size.width, size.height), output); av_frame_unref(capture.last); capture.fresh = true;
            if (av_frame_ref(capture.last, output) < 0) throw std::bad_alloc();
        }
        close(frame.p); frame.reset();
        if (size.width > 0 && size.height > 0 && (size.width != capture.poolSize.width || size.height != capture.poolSize.height)) {
            check(capture.pool->Recreate(capture.winrtDevice.p, 87, Impl::poolImages, size), "Redimensionnement de la fenêtre"); capture.poolSize = size;
        }
    }
    if (!output->buf[0] && capture.last->buf[0]) { if (av_frame_ref(output, capture.last) < 0) throw std::bad_alloc(); }
    return output->buf[0] != nullptr;
}
void forceDesktopDuplication(bool on) { duplicationForced = on; }
namespace {
// The picture a session hands over first, as it is on the screen.
QImage firstImage(ID3D11Device* device, ID3D11DeviceContext* context, wgc::Pool* pool, wgc::Session* session) {
    check(session->Start(), "Démarrage de Windows Graphics Capture");
    // The first image comes within a frame or two of the screen.
    Com<wgc::Frame> frame; const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!frame.p && std::chrono::steady_clock::now() < deadline) { check(pool->Next(frame.out()), "Lecture de la capture"); if (!frame.p) std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    if (!frame.p) throw std::runtime_error(trText("Windows n'a fourni aucune image de l'écran.").toStdString());
    Com<IInspectable> surface; Com<wgc::DxgiAccess> access; Com<ID3D11Texture2D> texture; wgc::Size content{};
    check(frame->ContentSize(&content), "Dimensions de l'image"); check(frame->Surface(surface.out()), "Surface capturée");
    check(surface->QueryInterface(wgc::dxgiAccessId, reinterpret_cast<void**>(access.out())), "Accès à la texture");
    check(access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(texture.out())), "Texture de capture");
    // Read back by the processor: a copy the card hands over, then mapped row by row.
    QImage image = textureImage(device, context, texture.p, QSize(content.width, content.height));
    close(frame.p);
    return image;
}
// The same picture read directly from the screen; a window is cut out of the screen it is on.
QImage duplicatedImage(HWND window, HMONITOR monitor, bool cursor, QString& error) {
    if (!window) return duplicatedScreenImage(monitor, cursor, error);
    const HMONITOR shown = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    const QRect area = IsIconic(window) ? QRect() : windowOnScreen(windowFrame(window), monitorArea(shown));
    if (area.isEmpty()) throw std::runtime_error(trText("La fenêtre choisie est réduite ou hors de l'écran.").toStdString());
    const QImage screen = duplicatedScreenImage(shown, cursor, error);
    return screen.isNull() ? screen : screen.copy(area);
}
}
namespace {
// StretchBlt reads the desktop surface without the system pointer. Match the
// recording option in this small preview, including its hotspot, and leave
// pixels painted by the game alone. No extra capture session is required.
void thumbnailPointer(HDC canvas, HWND window, const RECT& rect, QSize size) {
    CURSORINFO pointer{};
    pointer.cbSize=sizeof(pointer);
    if (!GetCursorInfo(&pointer) || !(pointer.flags & CURSOR_SHOWING) || !pointer.hCursor) return;
    auto point=pointer.ptScreenPos;
    if (window && !ScreenToClient(window,&point)) return;
    if (!PtInRect(&rect,point)) return;
    ICONINFO icon{};
    if (!GetIconInfo(pointer.hCursor,&icon)) return;
    BITMAP shape{};
    const auto bitmap=icon.hbmColor?icon.hbmColor:icon.hbmMask;
    if (bitmap && GetObjectW(bitmap,sizeof(shape),&shape)) {
        const int sw=rect.right-rect.left,sh=rect.bottom-rect.top;
        const int x=MulDiv(point.x-rect.left-int(icon.xHotspot),size.width(),sw);
        const int y=MulDiv(point.y-rect.top-int(icon.yHotspot),size.height(),sh);
        const int w=std::max(1,MulDiv(shape.bmWidth,size.width(),sw));
        const int h=std::max(1,MulDiv(icon.hbmColor?shape.bmHeight:shape.bmHeight/2,size.height(),sh));
        DrawIconEx(canvas,x,y,pointer.hCursor,w,h,0,nullptr,DI_NORMAL);
    }
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
}
}
QImage sourceThumbnail(const QString& targetId, bool cursor) {
    QString resolved;
    try{resolved=windowsVideoOptions(targetId);}catch(...){return {};}
    HWND window=nullptr;RECT r{};
    if(resolved.startsWith("hwnd=")){
        window=reinterpret_cast<HWND>(quintptr(resolved.mid(5).toULongLong()));
        if(!window||!IsWindow(window)||IsIconic(window)||!GetClientRect(window,&r))return {};
    }else{
        auto monitor=reinterpret_cast<HMONITOR>(quintptr(resolved.mid(9).toULongLong()));
        MONITORINFO info{};info.cbSize=sizeof(info);
        if(!monitor||!GetMonitorInfoW(monitor,&info))return {};
        r=info.rcMonitor;
    }
    const QSize source(r.right-r.left,r.bottom-r.top);
    if(source.isEmpty())return {};
    const auto size=source.scaled(396,222,Qt::KeepAspectRatio);
    const int w=size.width(),h=size.height();
    HDC dc=GetDC(window);if(!dc)return {};
    HDC mem=CreateCompatibleDC(dc);
    BITMAPINFO header{};auto& b=header.bmiHeader;b.biSize=sizeof(b);b.biWidth=w;b.biHeight=-h;
    b.biPlanes=1;b.biBitCount=32;b.biCompression=BI_RGB;
    void* bits=nullptr;
    auto bmp=CreateDIBSection(dc,&header,DIB_RGB_COLORS,&bits,nullptr,0);
    QImage output;
    if(mem&&bmp&&bits) {
        auto old=SelectObject(mem,bmp);SetStretchBltMode(mem,COLORONCOLOR);
        if(StretchBlt(mem,0,0,w,h,dc,r.left,r.top,source.width(),source.height(),SRCCOPY)) {
            if (cursor) thumbnailPointer(mem,window,r,size);
            GdiFlush();output=QImage(static_cast<uchar*>(bits),w,h,QImage::Format_RGB32).copy();
        }
        SelectObject(mem,old);
    }
    if(bmp)DeleteObject(bmp);
    if(mem)DeleteDC(mem);
    ReleaseDC(window,dc);return output;
}
QImage captureScreenImage(const QString& targetId, bool cursor, QString& error) {
    const HRESULT initialized = RoInitialize(RO_INIT_MULTITHREADED); const bool apartment = SUCCEEDED(initialized);
    QImage image;
    try {
        if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) check(initialized, "Initialisation de la capture");
        const QString resolved = windowsVideoOptions(targetId);
        HWND window = nullptr; HMONITOR monitor = nullptr;
        if (resolved.startsWith("hwnd=")) window = reinterpret_cast<HWND>(quintptr(resolved.mid(5).toULongLong())); else monitor = reinterpret_cast<HMONITOR>(quintptr(resolved.mid(9).toULongLong()));
        Com<ID3D11Device> device; Com<ID3D11DeviceContext> context;
        check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.out(), nullptr, context.out()), "Périphérique graphique D3D11");
        Com<IDXGIDevice> dxgi; check(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.out())), "Périphérique DXGI");
        Com<IInspectable> winrtDevice; check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.p, winrtDevice.out()), "Périphérique de capture");
        Com<wgc::ItemFactory> itemFactory; factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", wgc::itemFactoryId, reinterpret_cast<void**>(itemFactory.out()));
        Com<wgc::Item> item;
        if (window) check(itemFactory->ForWindow(window, wgc::itemId, reinterpret_cast<void**>(item.out())), "Capture de la fenêtre");
        else check(itemFactory->ForMonitor(monitor, wgc::itemId, reinterpret_cast<void**>(item.out())), "Capture du moniteur");
        wgc::Size size{}; check(item->GetSize(&size), "Dimensions de la source");
        Com<wgc::PoolFactory> poolFactory; factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", wgc::poolFactoryId, reinterpret_cast<void**>(poolFactory.out()));
        Com<wgc::Pool> pool; check(poolFactory->Create(winrtDevice.p, 87 /* B8G8R8A8_UNORM */, 1, size, pool.out()), "Buffer de capture GPU");
        Com<wgc::Session> session; check(pool->CreateSession(item.p, session.out()), "Session de capture");
        Com<wgc::Cursor> pointer; check(session->QueryInterface(wgc::cursorId, reinterpret_cast<void**>(pointer.out())), "Réglage du curseur"); check(pointer->Set(cursor), "Capture du curseur");
        const std::atomic_bool never{false};
        // Not started yet, the session has shown no border: the screen can still be read directly instead.
        if (duplicationForced || !disableBorder(session.p, never)) {
            QString failure; image = duplicatedImage(window, monitor, cursor, failure);
            if (image.isNull()) qWarning(qUtf8Printable(trText("Screenshot : lecture directe de l'écran impossible, la bordure de Windows reste : %s")), qUtf8Printable(failure));
        }
        if (image.isNull()) image = firstImage(device.p, context.p, pool.p, session.p);
        close(session.p); close(pool.p);
    } catch (const std::exception& failure) { error = QString::fromUtf8(failure.what()); image = {}; }
    if (apartment) RoUninitialize();
    return image;
}
}
