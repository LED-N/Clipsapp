#include "source_catalog.h"
#include "core/i18n.h"
#include "windows_com.h"
#include "windows_monitors.h"
#include "windows_process.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QSet>
#include <windows.h>
#include <dwmapi.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <tlhelp32.h>
#include <algorithm>

namespace clipsapp {
namespace {
SourceTarget deviceTarget(IMMDevice* device) {
    LPWSTR id = nullptr;
    if (FAILED(device->GetId(&id))) return {};
    SourceTarget target {QString::fromWCharArray(id), {}};
    CoTaskMemFree(id);
    Com<IPropertyStore> properties;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, properties.out()))) {
        PROPVARIANT name; PropVariantInit(&name);
        if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR) target.label = QString::fromWCharArray(name.pwszVal);
        PropVariantClear(&name);
    }
    if (target.label.isEmpty()) target.label = target.id;
    return target;
}
BOOL CALLBACK collectWindow(HWND hwnd, LPARAM argument) {
    if (!IsWindowVisible(hwnd) || GetWindowTextLengthW(hwnd) <= 0) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(hwnd, &pid);
    if (pid == static_cast<DWORD>(QCoreApplication::applicationPid())) return TRUE;
    RECT rect; if (!GetWindowRect(hwnd, &rect) || rect.right - rect.left < 64 || rect.bottom - rect.top < 64) return TRUE;
    const auto path = processPath(pid);
    if (path.isEmpty()) return TRUE;
    DWORD cloaked=0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return TRUE;
    // Use the full title: the capture resolver matches the exact caption.
    std::wstring title(size_t(GetWindowTextLengthW(hwnd))+1,L'\0');
    const int length = GetWindowTextW(hwnd,title.data(),int(title.size()));
    if (length == 0) return TRUE;
    const auto name = QString::fromWCharArray(title.data(), length);
    auto* list = reinterpret_cast<QList<SourceTarget>*>(argument);
    const auto id="window:" + path.toCaseFolded() + "|" + name;
    rememberVideoWindow(id,quintptr(hwnd),pid);
    list->append({id, name + " · " + QFileInfo(path).fileName()});
    return TRUE;
}
}
SourceCatalog SourceCatalog::discover() {
    SourceCatalog catalog;
    // Each screen by its path: the name of its device may go to another screen after a sleep.
    for (const auto& monitor : windowsMonitors()) catalog.videoTargets.append({monitorTargetId(monitor), monitorLabel(monitor)});
    EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&catalog.videoTargets));
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninitialize = SUCCEEDED(init);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) { catalog.notes << trText("Les périphériques audio ne peuvent pas être interrogés."); return catalog; }
    {
        Com<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, IID_IMMDeviceEnumerator, reinterpret_cast<void**>(enumerator.out())))) {
            catalog.notes << trText("La liste des périphériques audio est indisponible.");
        } else {
            QSet<QString> applications;
            for (const EDataFlow flow : {eCapture, eRender}) {
                Com<IMMDeviceCollection> devices;
                if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, devices.out()))) continue;
                UINT count = 0; devices->GetCount(&count);
                for (UINT index = 0; index < count; ++index) {
                    Com<IMMDevice> device;
                    if (FAILED(devices->Item(index, device.out()))) continue;
                    const auto target = deviceTarget(device.p);
                    if (target.id.isEmpty()) continue;
                    if (flow == eCapture) { catalog.microphones.append(target); continue; }
                    catalog.outputs.append(target);
                    Com<IAudioSessionManager2> manager;
                    if (FAILED(device->Activate(IID_IAudioSessionManager2, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(manager.out())))) continue;
                    Com<IAudioSessionEnumerator> sessions;
                    if (FAILED(manager->GetSessionEnumerator(sessions.out()))) continue;
                    int sessionCount = 0; sessions->GetCount(&sessionCount);
                    for (int sessionIndex = 0; sessionIndex < sessionCount; ++sessionIndex) {
                        Com<IAudioSessionControl> control;
                        if (FAILED(sessions->GetSession(sessionIndex, control.out()))) continue;
                        Com<IAudioSessionControl2> control2;
                        if (FAILED(control->QueryInterface(IID_IAudioSessionControl2, reinterpret_cast<void**>(control2.out())))) continue;
                        DWORD pid = 0;
                        if (FAILED(control2->GetProcessId(&pid)) || pid == 0 || pid == static_cast<DWORD>(QCoreApplication::applicationPid())) continue;
                        const auto path = processPath(pid); const auto identity = path.toCaseFolded();
                        if (path.isEmpty() || applications.contains(identity)) continue;
                        applications.insert(identity);
                        catalog.applications.append({path, QFileInfo(path).fileName()});
                    }
                }
            }
        }
    }
    if (uninitialize) CoUninitialize();
    std::sort(catalog.applications.begin(), catalog.applications.end(), [](const auto& a, const auto& b) { return a.label.localeAwareCompare(b.label) < 0; });
    // The programs of the session only: those of the system cannot be inspected and are left out.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        QSet<QString> running; PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) do {
            if (entry.th32ProcessID == static_cast<DWORD>(QCoreApplication::applicationPid())) continue;
            const auto path = processPath(entry.th32ProcessID); const auto identity = applicationIdentity(path);
            if (path.isEmpty() || running.contains(identity)) continue;
            running.insert(identity); catalog.runningApplications.append({path, QFileInfo(path).fileName()});
        } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
    }
    std::sort(catalog.runningApplications.begin(),catalog.runningApplications.end(),[](const auto& a,const auto& b) {
        const auto cmp=a.label.compare(b.label,Qt::CaseInsensitive);
        return cmp?cmp<0:a.id<b.id;
    });
    return catalog;
}
}
