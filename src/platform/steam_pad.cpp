#include "steam_pad.h"
#include "gamepad.h"
#include <QCryptographicHash>
#ifdef Q_OS_WIN
#include <windows.h>
extern "C" {
#include <hidsdi.h>
}
#include <algorithm>
#include <array>
#include <vector>

namespace clipsapp {
namespace {
// Valve Steam Controller 2026, USB, Bluetooth, Puck and integrated receiver.
// IDs and report field definitions are documented by the Linux HID project.
// https://github.com/torvalds/linux/blob/master/drivers/hid/hid-ids.h
// https://github.com/torvalds/linux/blob/master/drivers/hid/hid-steam.c
bool controller(HANDLE raw) {
    RID_DEVICE_INFO info{};
    UINT bytes=info.cbSize=sizeof(info);
    if (GetRawInputDeviceInfoW(raw,RIDI_DEVICEINFO,&info,&bytes)==UINT(-1) || info.dwType!=RIM_TYPEHID)
        return false;
    const auto& id=info.hid;
    return id.dwVendorId==0x28de && id.dwProductId>=0x1302 && id.dwProductId<=0x1305 &&
           (id.usUsagePage>=0xff00 || (id.usUsagePage==1 && (id.usUsage==4 || id.usUsage==5)));
}

struct Slot {
    HANDLE raw=nullptr, file=INVALID_HANDLE_VALUE;
    OVERLAPPED operation{};
    bool pending=false, present=false;
    DWORD length=0;
    std::array<unsigned char,128> packet{};
    qint64 lastReport=-1;
    int mask=-1;
    QString identity;
    ~Slot() { close(); }
    void close() {
        if (file!=INVALID_HANDLE_VALUE) {
            if (pending) {
                CancelIoEx(file,&operation);
                DWORD ignored=0;
                GetOverlappedResult(file,&operation,&ignored,TRUE);
            }
            CloseHandle(file);
        }
        if (operation.hEvent) CloseHandle(operation.hEvent);
        raw=nullptr; file=INVALID_HANDLE_VALUE; operation={};
        pending=false; present=false; lastReport=-1; mask=-1; identity.clear();
    }
    void open(HANDLE id) {
        UINT count=0;
        if (GetRawInputDeviceInfoW(id,RIDI_DEVICENAME,nullptr,&count)!=0 || !count || count>32768) return;
        std::vector<wchar_t> name(count+1,0);
        if (GetRawInputDeviceInfoW(id,RIDI_DEVICENAME,name.data(),&count)==UINT(-1)) return;
        file=CreateFileW(name.data(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        if (file==INVALID_HANDLE_VALUE) return;
        PHIDP_PREPARSED_DATA info=nullptr;
        if (!HidD_GetPreparsedData(file,&info)) { close(); return; }
        HIDP_CAPS caps{};
        const auto status=HidP_GetCaps(info,&caps);
        HidD_FreePreparsedData(info);
        length=caps.InputReportByteLength;
        if (status!=HIDP_STATUS_SUCCESS || length<46 || length>packet.size()) { close(); return; }
        operation.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!operation.hEvent) { close(); return; }
        // A raw HANDLE and the polling slot are temporary. Keep the HID
        // interface stable across rescans without persisting its Windows path.
        const auto path=QString::fromWCharArray(name.data()).toCaseFolded().toUtf8();
        identity="steam:"+QString::fromLatin1(QCryptographicHash::hash(path,QCryptographicHash::Sha256).toHex());
        raw=id;
        present=true;
    }
    void read(qint64 now,int index,const SteamPads::Sample& send) {
        // Drain a bounded chunk from the driver's ring. Preserve short presses
        // inside a polling interval, sending only button edges to the UI.
        for (int i=0;i<48;++i) {
            if (!pending) {
                ResetEvent(operation.hEvent);
                if (!ReadFile(file,packet.data(),length,nullptr,&operation) && GetLastError()!=ERROR_IO_PENDING) {
                    close();
                    return;
                }
                pending=true;
            }
            DWORD received=0;
            if (!GetOverlappedResult(file,&operation,&received,FALSE)) {
                if (GetLastError()!=ERROR_IO_INCOMPLETE) close();
                break;
            }
            pending=false;
            const int buttons=Gamepad::steamMask(QByteArrayView(reinterpret_cast<const char*>(packet.data()),received));
            if (buttons<0) continue;
            lastReport=now;
            if (mask!=buttons) { mask=buttons; send(index,buttons,identity); }
        }
        // A wireless receiver can stay present while its controller disconnects.
        if (now-lastReport>1800) mask=-1;
    }
};
}
struct SteamPads::State {
    std::array<Slot,4> pads{};
    qint64 nextScan=0;
    void refresh(qint64 now) {
        if (now<nextScan) return;
        nextScan=now+2600;
        UINT count=0;
        constexpr UINT bytes=sizeof(RAWINPUTDEVICELIST);
        if (GetRawInputDeviceList(nullptr,&count,bytes)!=0 || count>4096) return;
        std::vector<RAWINPUTDEVICELIST> list(count+1);
        ++count;
        const auto n=GetRawInputDeviceList(list.data(),&count,bytes);
        if (n==UINT(-1) || n>list.size()) return;
        for (auto& pad:pads) pad.present=false;
        for (UINT i=0;i<n;++i) {
            if (list[i].dwType!=RIM_TYPEHID) continue;
            const auto id=list[i].hDevice;
            if (!id) continue;
            const auto known=std::find_if(pads.begin(),pads.end(),[id](const Slot& s){return s.raw==id;});
            if (known!=pads.end()) { known->present=true; continue; }
            if (!controller(id)) continue;
            const auto empty=std::find_if(pads.begin(),pads.end(),[](const Slot& s){return !s.raw;});
            if (empty!=pads.end()) empty->open(id);
        }
        for (auto& pad:pads) if (pad.raw && !pad.present) pad.close();
    }
};
SteamPads::SteamPads() : m(std::make_unique<State>()) {}
SteamPads::~SteamPads()=default;
bool SteamPads::poll(qint64 now,const Sample& send) {
    m->refresh(now);
    bool active=false;
    for (int i=0;i<int(m->pads.size());++i) {
        auto& pad=m->pads[i];
        if (pad.raw) pad.read(now,i,send);
        active |= pad.mask>=0;
        send(i,pad.mask,pad.identity);
    }
    return active;
}
}
#endif
