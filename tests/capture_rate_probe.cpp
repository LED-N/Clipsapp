// A manual probe: how many images per second Windows Graphics Capture really hands over for a
// screen whose content changes at every refresh, with the update interval Windows uses by itself
// or the one given. It shows a small animated window, captures the screen it is on, and counts.
// Nothing is saved: only the figures are written.
#include "platform/fine_wait.h"
#include "platform/windows_capture_abi.h"
#include "platform/windows_com.h"
#include "platform/windows_monitors.h"
#include <QScreen>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRasterWindow>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>
#include <d3d11.h>
#include <roapi.h>
#include <winstring.h>
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*, IInspectable**);
using namespace clipsapp;
namespace {
// Repainted as often as the screen takes it: every refresh shows a new picture.
class Moving final : public QRasterWindow {
public:
    Moving() { setFlags(Qt::Tool | Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint); resize(320, 180); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); ++m_step; painter.fillRect(QRect(0, 0, width(), height()), QColor::fromHsv(int(m_step * 7 % 360), 200, 220));
        painter.fillRect(int(m_step * 5 % 300), 60, 20, 60, Qt::black);
    }
private:
    quint64 m_step = 0;
};
void factory(const wchar_t* name, REFIID id, void** output) {
    HSTRING string; check(WindowsCreateString(name, UINT32(wcslen(name)), &string), "Nom");
    const HRESULT result = RoGetActivationFactory(string, id, output); WindowsDeleteString(string); check(result, "Windows Graphics Capture");
}
}
int main(int argc, char** argv) {
    QGuiApplication application(argc, argv);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"interval-us", "Update interval asked of the capture, in microseconds; left to Windows when absent", "microseconds"});
    parser.addOption({"screen", "Which screen shows the animated window, by its rank", "rank", "0"});
    parser.addOption({"seconds", "How long to count", "seconds", "5"}); parser.process(application);
    Moving window; const auto screens = QGuiApplication::screens();
    if (const int rank = parser.value("screen").toInt(); rank >= 0 && rank < screens.size()) { window.setScreen(screens[rank]); window.setPosition(screens[rank]->geometry().topLeft() + QPoint(120, 120)); }
    window.show();
    QTimer repaint; QObject::connect(&repaint, &QTimer::timeout, &window, [&window] { window.update(); }); repaint.setTimerType(Qt::PreciseTimer); repaint.start(2);
    const HMONITOR monitor = MonitorFromWindow(reinterpret_cast<HWND>(window.winId()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW details{}; details.cbSize = sizeof(details); GetMonitorInfoW(monitor, &details);
    DEVMODEW mode{}; mode.dmSize = sizeof(mode); EnumDisplaySettingsW(details.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    const int seconds = std::clamp(parser.value("seconds").toInt(), 2, 60);
    QJsonObject report{{"refreshHz", int(mode.dmDisplayFrequency)}, {"seconds", seconds}};
    for (const auto& screen : windowsMonitors()) if (screen.handle == monitor) report.insert("targetId", monitorTargetId(screen));
    std::atomic_bool done{false}; QString error;
    std::thread capture([&] {
        try {
            check(RoInitialize(RO_INIT_MULTITHREADED), "Initialisation");
            {
                Com<ID3D11Device> device; Com<ID3D11DeviceContext> context;
                check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.out(), nullptr, context.out()), "D3D11");
                Com<IDXGIDevice> dxgi; check(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgi.out())), "DXGI");
                Com<IInspectable> winrtDevice; check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.p, winrtDevice.out()), "Périphérique de capture");
                Com<wgc::ItemFactory> itemFactory; factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", wgc::itemFactoryId, reinterpret_cast<void**>(itemFactory.out()));
                Com<wgc::Item> item; check(itemFactory->ForMonitor(monitor, wgc::itemId, reinterpret_cast<void**>(item.out())), "Écran");
                wgc::Size size{}; check(item->GetSize(&size), "Dimensions");
                Com<wgc::PoolFactory> poolFactory; factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", wgc::poolFactoryId, reinterpret_cast<void**>(poolFactory.out()));
                Com<wgc::Pool> pool; check(poolFactory->Create(winrtDevice.p, 87, 2, size, pool.out()), "Buffer de capture");
                Com<wgc::Session> session; check(pool->CreateSession(item.p, session.out()), "Session");
                Com<wgc::UpdateInterval> pace; const bool paced = SUCCEEDED(session->QueryInterface(wgc::updateIntervalId, reinterpret_cast<void**>(pace.out())));
                report.insert("intervalSupported", paced);
                if (paced) { INT64 before = -1; pace->Get(&before); report.insert("intervalDefault100ns", qint64(before)); }
                if (paced && parser.isSet("interval-us")) { check(pace->Set(parser.value("interval-us").toLongLong() * 10), "Intervalle"); INT64 now = -1; pace->Get(&now); report.insert("intervalSet100ns", qint64(now)); }
                check(session->Start(), "Démarrage");
                const FineWait pause(true); std::vector<qint64> times;
                const auto started = std::chrono::steady_clock::now(), counted = started + std::chrono::seconds(1), end = counted + std::chrono::seconds(seconds);
                while (std::chrono::steady_clock::now() < end) {
                    Com<wgc::Frame> frame; check(pool->Next(frame.out()), "Lecture");
                    if (!frame.p) { pause.waitTicks(5000); continue; }
                    INT64 time = 0; frame->Time(&time);
                    // The first second lets the session settle.
                    if (std::chrono::steady_clock::now() >= counted) times.push_back(time);
                    Com<wgc::Closable> closable; if (SUCCEEDED(frame->QueryInterface(wgc::closableId, reinterpret_cast<void**>(closable.out())))) closable->Close();
                }
                std::vector<double> gaps; for (size_t at = 1; at < times.size(); ++at) gaps.push_back((times[at] - times[at - 1]) / 10000.0);
                std::sort(gaps.begin(), gaps.end());
                report.insert("frames", qint64(times.size())); report.insert("framesPerSecond", times.size() / double(seconds));
                if (!gaps.empty()) { report.insert("gapMedianMs", gaps[gaps.size() / 2]); report.insert("gapP99Ms", gaps[size_t(gaps.size() * 0.99)]); report.insert("gapMaxMs", gaps.back()); }
                Com<wgc::Closable> closing; if (SUCCEEDED(session->QueryInterface(wgc::closableId, reinterpret_cast<void**>(closing.out())))) closing->Close();
                if (SUCCEEDED(pool->QueryInterface(wgc::closableId, reinterpret_cast<void**>(closing.out())))) closing->Close();
            }
            RoUninitialize();
        } catch (const std::exception& failure) { error = QString::fromUtf8(failure.what()); }
        done = true;
    });
    QTimer poll; QObject::connect(&poll, &QTimer::timeout, &application, [&] { if (done) application.quit(); }); poll.start(50);
    application.exec(); capture.join();
    report.insert("error", error);
    const auto json = QJsonDocument(report).toJson(QJsonDocument::Indented); std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
    return error.isEmpty() ? 0 : 1;
}
