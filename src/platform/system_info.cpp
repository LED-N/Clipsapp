#include "system_info.h"
#include "core/i18n.h"
#include <QDir>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
extern "C" {
#include <libavutil/avutil.h>
}
#ifdef Q_OS_WIN
#include "platform/windows_monitors.h"
#include <windows.h>
#include <winioctl.h>
#include <dxgi1_6.h>
#include <powrprof.h>
#include <tlhelp32.h>
#endif

namespace clipsapp {
QString systemDescription() {
    return QStringLiteral("%1 (%2 %3) · %4").arg(QSysInfo::prettyProductName(), QSysInfo::kernelType(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
}
qint64 physicalMemoryBytes() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX status{}; status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? qint64(status.ullTotalPhys) : 0;
#else
    return 0;
#endif
}
int rotationalDrive(const QString& folder) {
#ifdef Q_OS_WIN
    // The volume is opened without any access right: asking how it seeks needs no administrator.
    wchar_t mount[MAX_PATH]; const auto path = QDir::toNativeSeparators(QDir::cleanPath(folder));
    if (!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(path.utf16()), mount, MAX_PATH)) return -1;
    auto volume = QString::fromWCharArray(mount); if (!volume.endsWith('\\') || volume.size() != 3) return -1;
    volume = QStringLiteral("\\\\.\\") + volume.left(2);
    const HANDLE device = CreateFileW(reinterpret_cast<LPCWSTR>(volume.utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (device == INVALID_HANDLE_VALUE) return -1;
    STORAGE_PROPERTY_QUERY query{}; query.PropertyId = StorageDeviceSeekPenaltyProperty; query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR answer{}; DWORD size = 0;
    const bool known = DeviceIoControl(device, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &answer, sizeof(answer), &size, nullptr) && size >= sizeof(answer);
    CloseHandle(device);
    return known ? (answer.IncursSeekPenalty ? 1 : 0) : -1;
#else
    Q_UNUSED(folder); return -1;
#endif
}
QStringList graphicsAdapters() {
    QStringList adapters;
#ifdef Q_OS_WIN
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return adapters;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT index = 0; factory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index) {
        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) && !(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            auto text = QString::fromWCharArray(description.Description);
            // The version of the user-mode driver, as Windows lists it for the card.
            LARGE_INTEGER driver{};
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver)))
                text += trText(" · pilote %1.%2.%3.%4").arg(HIWORD(driver.HighPart)).arg(LOWORD(driver.HighPart)).arg(HIWORD(driver.LowPart)).arg(LOWORD(driver.LowPart));
            text += trText(" · %1 Mio dédiés").arg(qulonglong(description.DedicatedVideoMemory / 1048576));
            if (!adapters.contains(text)) adapters.append(text);
        }
        adapter->Release();
    }
    factory->Release();
#endif
    return adapters;
}
QList<ScreenFacts> screenFacts() {
    QList<ScreenFacts> screens;
#ifdef Q_OS_WIN
    for (const auto& monitor : windowsMonitors()) {
        ScreenFacts facts; facts.handle = monitor.handle; facts.name = monitorName(monitor) + (monitor.name.isEmpty() ? QString() : QStringLiteral(" · ") + monitor.name);
        facts.width = monitor.area.width(); facts.height = monitor.area.height(); facts.primary = monitor.primary;
        DEVMODEW mode{}; mode.dmSize = sizeof(mode);
        if (EnumDisplaySettingsW(reinterpret_cast<LPCWSTR>(monitor.device.utf16()), ENUM_CURRENT_SETTINGS, &mode)) facts.hertz = int(mode.dmDisplayFrequency);
        screens.append(facts);
    }
    // The card each screen is plugged into, and whether Windows sends it HDR.
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return screens;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT index = 0; factory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index) {
        DXGI_ADAPTER_DESC1 card{}; adapter->GetDesc1(&card); IDXGIOutput* output = nullptr;
        for (UINT rank = 0; adapter->EnumOutputs(rank, &output) != DXGI_ERROR_NOT_FOUND; ++rank) {
            DXGI_OUTPUT_DESC description{};
            if (SUCCEEDED(output->GetDesc(&description))) for (auto& facts : screens) if (facts.handle == description.Monitor) {
                facts.adapter = QString::fromWCharArray(card.Description);
                IDXGIOutput6* newest = nullptr; DXGI_OUTPUT_DESC1 colours{};
                if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&newest)))) { if (SUCCEEDED(newest->GetDesc1(&colours))) facts.hdr = colours.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020; newest->Release(); }
            }
            output->Release();
        }
        adapter->Release();
    }
    factory->Release();
#endif
    return screens;
}
PowerFacts powerFacts() {
    PowerFacts facts;
#ifdef Q_OS_WIN
    QStringList parts; SYSTEM_POWER_STATUS status{};
    if (GetSystemPowerStatus(&status)) {
        const bool battery = status.BatteryFlag != 255 && !(status.BatteryFlag & 128);
        facts.onBattery = battery && status.ACLineStatus == 0; facts.saver = status.SystemStatusFlag == 1;
        parts << (facts.onBattery ? trText("sur batterie") + (status.BatteryLifePercent <= 100 ? QStringLiteral(" (%1 %)").arg(status.BatteryLifePercent) : QString()) : battery ? trText("portable sur secteur") : trText("sur secteur"));
        if (facts.saver) parts << trText("économiseur d'énergie actif");
    }
    GUID* scheme = nullptr;
    if (PowerGetActiveScheme(nullptr, &scheme) == ERROR_SUCCESS && scheme) {
        wchar_t name[256]{}; DWORD size = sizeof(name) - sizeof(wchar_t);
        if (PowerReadFriendlyName(nullptr, scheme, nullptr, nullptr, reinterpret_cast<PUCHAR>(name), &size) == ERROR_SUCCESS && name[0]) parts << trText("mode de gestion de l'alimentation « %1 »").arg(QString::fromWCharArray(name));
        LocalFree(scheme);
    }
    // The slider of Windows 10 and 11 (« Mode d'alimentation ») lies over the plan; older systems do not have it.
    if (const HMODULE library = LoadLibraryW(L"powrprof.dll")) {
        using Overlay = DWORD (WINAPI*)(GUID*); GUID overlay{};
        if (const auto effective = reinterpret_cast<Overlay>(reinterpret_cast<void*>(GetProcAddress(library, "PowerGetEffectiveOverlayScheme"))); effective && effective(&overlay) == ERROR_SUCCESS) {
            if (overlay.Data1 == 0xded574b5) parts << trText("réglage « Performances optimales »");
            else if (overlay.Data1 == 0x961cc777) parts << trText("réglage « Meilleure efficacité énergétique »");
            else if (overlay.Data1 == 0x3af9b8d9) parts << trText("réglage « Meilleures performances »");
            else if (overlay.Data1 == 0) parts << trText("réglage « Équilibré »");
        }
        FreeLibrary(library);
    }
    facts.description = parts.join(QStringLiteral(" · "));
#endif
    return facts;
}
QStringList machineDescription() {
    QStringList lines;
#ifdef Q_OS_WIN
    const auto gib = [](quint64 bytes) { return QString::number(double(bytes) / 1073741824.0, 'f', 1).replace('.', englishUi() ? '.' : ','); };
    const QSettings processor(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"), QSettings::NativeFormat);
    lines << trText("Processeur : %1 · %2 fils").arg(processor.value(QStringLiteral("ProcessorNameString"), trText("inconnu")).toString().simplified()).arg(QThread::idealThreadCount());
    MEMORYSTATUSEX memory{}; memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) lines << trText("Mémoire : %1 Gio, dont %2 libres").arg(gib(memory.ullTotalPhys), gib(memory.ullAvailPhys));
    if (const auto power = powerFacts(); !power.description.isEmpty()) lines << trText("Alimentation : ") + power.description;
    // What Windows itself does around a game: who schedules the card, the game mode, its own recorder.
    const QSettings drivers(QStringLiteral("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers"), QSettings::Registry64Format);
    const QSettings bar(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\GameBar"), QSettings::NativeFormat);
    const QSettings recorder(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR"), QSettings::NativeFormat);
    const int scheduling = drivers.value(QStringLiteral("HwSchMode"), 0).toInt();
    QStringList windows{trText("planification de la carte graphique par le matériel (HAGS) %1").arg(scheduling == 2 ? trText("activée") : scheduling == 1 ? trText("désactivée") : trText("absente"))};
    windows << trText("mode Jeu %1").arg(bar.value(QStringLiteral("AutoGameModeEnabled"), 1).toInt() ? trText("activé") : trText("désactivé"));
    const bool clips = recorder.value(QStringLiteral("AppCaptureEnabled"), 0).toInt(), background = recorder.value(QStringLiteral("HistoricalCaptureEnabled"), 0).toInt();
    windows << trText("enregistrement de la Game Bar %1").arg(!clips ? trText("désactivé") : background ? trText("activé, en arrière-plan aussi") : trText("activé, sans arrière-plan"));
    lines << trText("Windows : ") + windows.join(QStringLiteral(" · "));
    const DWORD priority = GetPriorityClass(GetCurrentProcess());
    lines << trText("Clipsapp : priorité %1").arg(priority == HIGH_PRIORITY_CLASS ? trText("haute") : priority == ABOVE_NORMAL_PRIORITY_CLASS ? trText("supérieure à la normale") : priority == NORMAL_PRIORITY_CLASS ? trText("normale") : priority == BELOW_NORMAL_PRIORITY_CLASS ? trText("inférieure à la normale") : priority == IDLE_PRIORITY_CLASS ? trText("basse") : trText("temps réel"));
#endif
    return lines;
}
QStringList otherRecorders() {
    QStringList found;
#ifdef Q_OS_WIN
    // By the file name of their program, in small letters, without « .exe ».
    static const struct { const char* program; const char* name; } known[]{
        {"obs64", "OBS Studio"}, {"obs32", "OBS Studio"}, {"streamlabs obs", "Streamlabs"}, {"streamlabs desktop", "Streamlabs"}, {"medal", "Medal"}, {"medalencoder", "Medal"},
        {"nvidia share", "la superposition NVIDIA (Instant Replay)"}, {"nvidia overlay", "la superposition NVIDIA (Instant Replay)"}, {"gamebar", "Xbox Game Bar"}, {"gamebarftserver", "Xbox Game Bar"}, {"bcastdvruserservice", "Xbox Game Bar"},
        {"amddvr", "AMD ReLive"}, {"amdrsserv", "AMD ReLive"}, {"outplayed", "Outplayed"}, {"overwolf", "Overwolf"}, {"steelseriesgg", "SteelSeries GG (Moments)"}, {"steelseriescaptureservice", "SteelSeries GG (Moments)"},
        {"action", "Mirillis Action!"}, {"bdcam", "Bandicam"}, {"xsplit.core", "XSplit"}, {"insightscapture", "Insights Capture"}, {"playstv", "Plays.tv"}, {"sharex", "ShareX"}, {"gyazoreplay", "Gyazo Replay"}, {"powerdirector", "PowerDirector"},
    };
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (snapshot == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) do {
        auto program = QString::fromWCharArray(entry.szExeFile).toLower(); if (program.endsWith(QLatin1String(".exe"))) program.chop(4);
        for (const auto& item : known) if (program == QLatin1String(item.program)) { const auto name = trText(item.name); if (!found.contains(name)) found.append(name); }
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
#endif
    return found;
}
QString mediaLibraries() { return QStringLiteral("Qt %1 · FFmpeg %2").arg(QString::fromLatin1(qVersion()), QString::fromLatin1(av_version_info())); }
}
