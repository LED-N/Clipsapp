#include "gamepad.h"
#include "core/i18n.h"
#include "steam_pad.h"
#include <QElapsedTimer>
#include <QStringList>
#include <QUuid>
#ifdef Q_OS_WIN
#include <windows.h>
#include <xinput.h>
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>
#include <memory>
#include <algorithm>
#endif
namespace clipsapp {
int Gamepad::steamMask(QByteArrayView report) {
    // Report identifier, sequence number, then four bytes of buttons.
    // The Windows HID stack may pad a short report to the collection's maximum.
    if (report.isEmpty() || report.size()>128) return -1;
    const auto* data=reinterpret_cast<const unsigned char*>(report.data());
    if (!((data[0]==0x42 && report.size()>=54) || (data[0]==0x45 && report.size()>=46))) return -1;
    const int front=data[2], right=data[3], left=data[4], pads=data[5];
    int held=(front&15)<<12;
    const auto map=[&held](bool down,int to) { if (down) held|=1<<to; };
    map(right&32,0); map(right&4,1); map(right&16,2); map(right&8,3); // directions
    map(front&64,4); map(right&64,5); map(right&128,6); map(front&32,7);
    map(left&8,8); map(right&2,9);
    map(pads&8,16); map(left&128,17); // full trigger presses
    map(left&1,21); map(front&16,22); // Steam, quick access
    map(pads&4,23); map(left&64,24); // pad clicks, not touches
    map(left&2,25); map(front&128,26); map(left&4,27); map(right&1,28);
    return held;
}
int Gamepad::sonyMask(unsigned buttons, unsigned pov) {
    // Windows DirectInput. Bits keep their original physical positions so
    // existing configurations can be read on DualShock 4 and DualSense.
    constexpr int mapping[] = {0x4000,0x1000,0x2000,0x8000,0x100,0x200,
        1<<16,1<<17,32,16,64,128,1<<18,1<<19,1<<20};
    int mask = 0;
    for (unsigned i=0; i<15; ++i) if (buttons & (1u<<i)) mask |= mapping[i];
    constexpr int arrows[] = {1,9,8,10,2,6,4,5};
    if (pov < 36000) mask |= arrows[((pov+2250)/4500)%8];
    return mask;
}
#ifdef Q_OS_WIN
namespace {
// DirectInput is only acquired while the settings or replay needs it.
// The hidden top-level HWND belongs to the polling thread, never the game.
class SonyPads {
    struct Slot {
        GUID guid{};
        IDirectInputDevice8W* device = nullptr;
        bool present = false;
        QString identity;
        bool mapped[2]{};
        int previous = 0;
        void close() {
            if (device) { device->Unacquire(); device->Release(); }
            *this = {};
        }
    };
    HWND owner = nullptr;
    IDirectInput8W* api = nullptr;
    Slot devices[4];
    qint64 nextScan = 0;
    static BOOL CALLBACK detect(const DIDEVICEINSTANCEW* info,void* context) {
        if (LOWORD(info->guidProduct.Data1) != 0x054c) return DIENUM_CONTINUE;
        int kind;
        switch(HIWORD(info->guidProduct.Data1)) {
        case 0x05c4: case 0x09cc: case 0x0ba0: kind=4; break;
        case 0x0ce6: case 0x0df2: kind=5; break;
        default: return DIENUM_CONTINUE;
        }
        auto& self=*static_cast<SonyPads*>(context);
        Slot* freeSlot=nullptr;
        for(auto& slot:self.devices) {
            if (!slot.device) { if(!freeSlot) freeSlot=&slot; continue; }
            if (IsEqualGUID(slot.guid,info->guidInstance)) {
                slot.present=true; return DIENUM_CONTINUE;
            }
        }
        if (!freeSlot) return DIENUM_CONTINUE;
        auto& slot=*freeSlot;
        if (FAILED(self.api->CreateDevice(info->guidInstance,&slot.device,nullptr))) return DIENUM_CONTINUE;
        if (FAILED(slot.device->SetDataFormat(&c_dfDIJoystick2)) ||
            FAILED(slot.device->SetCooperativeLevel(self.owner,DISCL_BACKGROUND|DISCL_NONEXCLUSIVE))) {
            slot.close(); return DIENUM_CONTINUE;
        }
        slot.guid=info->guidInstance; slot.present=true;
        slot.identity=(kind==4?QStringLiteral("ds4:"):QStringLiteral("ps:"))+
                      QUuid(slot.guid).toString(QUuid::WithoutBraces);
        for (int i=0;i<2;++i) {
            DIPROPRANGE range{};
            range.diph.dwSize=sizeof(range); range.diph.dwHeaderSize=sizeof(range.diph);
            range.diph.dwHow=DIPH_BYOFFSET; range.diph.dwObj=i?DIJOFS_RY:DIJOFS_RX;
            range.lMin=0; range.lMax=255;
            slot.mapped[i]=SUCCEEDED(slot.device->SetProperty(DIPROP_RANGE,&range.diph));
        }
        slot.device->Acquire();
        return DIENUM_CONTINUE;
    }
public:
    SonyPads() {
        owner=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,
            0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(owner) DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,
                                    reinterpret_cast<void**>(&api),nullptr);
    }
    ~SonyPads() {
        for(auto& slot:devices) slot.close();
        if(api) api->Release();
        if(owner) DestroyWindow(owner);
    }
    void refresh(qint64 now) {
        if(!api) return;
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        if(now<nextScan) return;
        nextScan=now+2500;
        for(auto& slot:devices) slot.present=false;
        if(SUCCEEDED(api->EnumDevices(DI8DEVCLASS_GAMECTRL,detect,this,DIEDFL_ATTACHEDONLY)))
            for(auto& slot:devices) if(!slot.present) slot.close();
    }
    int read(int index, QString& identity) {
        auto& slot=devices[index]; auto* d=slot.device;
        if(!d) return -1;
        DIJOYSTATE2 state{}; state.rgdwPOV[0]=0xffffffffu;
        d->Poll();
        if(FAILED(d->GetDeviceState(sizeof(state), &state))) {
            if (FAILED(d->Acquire())) return -1;
            d->Poll();
            if(FAILED(d->GetDeviceState(sizeof(state), &state))) return -1;
        }
        identity=slot.identity;
        unsigned buttons=0;
        for(int i=0;i<15;++i) if (state.rgbButtons[i]&0x80) buttons|=1u<<i;
        int result=Gamepad::sonyMask(buttons,state.rgdwPOV[0]);
        for(int i=0;i<2;++i) {
            const int bit=1<<(16+i);
            if(slot.mapped[i] && (i?state.lRy:state.lRx) >= ((slot.previous&bit)?80:140)) result|=bit;
        }
        slot.previous=result;
        return result;
    }
};
}
#endif
Gamepad::Gamepad(QObject* parent) : QThread(parent) { m_last.fill(-1); }
Gamepad::~Gamepad() {
    { QMutexLocker lock(&m_mutex); m_exit = true; m_wake.wakeAll(); }
    wait();
}
int Gamepad::selectedDevice() const {
    if (m_pad>=0) return m_pad;
    int selected=-1;
    for (int i=0;i<PadCount;++i)
        if (m_last[i]>=0 && (selected<0 || m_activity[i]>m_activity[selected])) selected=i;
    return selected;
}
QString Gamepad::activeId() const {
    const auto index=selectedDevice();
    return index<0 ? QString{} : m_ids[index];
}
QStringList Gamepad::devices() const {
    QStringList ids;
    for (int i=0;i<PadCount;++i) if(m_last[i]>=0) ids << m_ids[i];
    return ids;
}
bool Gamepad::steamConnected() const {
    for (int i=8;i<PadCount;++i) if (m_last[i]>=0) return true;
    return false;
}
bool Gamepad::showingSteam() const { return selectedDevice()>=8; }
bool Gamepad::showingSony() const {
    const auto i=selectedDevice();
    return i>=4 && i<8;
}
bool Gamepad::showingDualShock() const { return activeId().startsWith("ds4:"); }
QString Gamepad::deviceNames() const {
    QStringList names;
    for (int i=0;i<PadCount;++i) if(m_last[i]>=0)
        names << (i<4 ? "Xbox" : i>=8 ? "Steam Controller" : m_ids[i].startsWith("ds4:") ? "DualShock 4" : "DualSense");
    names.removeDuplicates();
    return names.join(" · ");
}
QString Gamepad::describe(int mask, bool sony) {
    static const char* names[] = {"Haut","Bas","Gauche","Droite","Menu","Vue","LS","RS","LB","RB","","","A","B","X","Y","LT","RT","PS","Pavé tactile","Micro"};
    static const char* ps[] = {"Haut","Bas","Gauche","Droite","Options","Share / Create","L3","R3","L1","R1","","","Croix","Rond","Carré","Triangle","L2","R2","PS","Pavé tactile","Micro"};
    const auto* labels=sony?ps:names;
    QStringList out;
    for (int i = 0; i < 21; ++i) if ((mask & (1 << i)) && *labels[i]) out << trText(labels[i]);
    static const char* valve[]={"Steam","Accès","Pavé gauche","Pavé droit","L4","R4","L5","R5"};
    for (int i=0;i<8;++i) if (mask & (1<<(21+i))) out << trText(valve[i]);
    return out.join(" + ");
}
int Gamepad::connected() const {
    int count = 0;
    for (int held : m_last) if (held >= 0) ++count;
    return count;
}
void Gamepad::updateSlot(int i) {
    auto keys=resolvePad(m_ids[i],m_bindings,m_legacy);
    if (!m_replayEnabled) keys.replay=0;
    if (!m_screenshotEnabled) keys.screenshot=0;
    if (m_keys[i].replay!=keys.replay)
        m_latches[i].armed=m_last[i]>=0 && !(m_last[i]&keys.replay);
    if (m_keys[i].screenshot!=keys.screenshot)
        m_shotLatches[i].armed=m_last[i]>=0 && !(m_last[i]&keys.screenshot);
    m_keys[i]=keys;
}
void Gamepad::setBindings(const AppConfig& config,bool replayEnabled,bool screenshotEnabled) {
    const PadButtons legacy{config.replayButtons,config.screenshotButtons};
    if (m_replayEnabled==replayEnabled && m_screenshotEnabled==screenshotEnabled &&
        m_legacy==legacy && m_bindings==config.padBindings) return;
    m_legacy=legacy; m_bindings=config.padBindings;
    m_replayEnabled=replayEnabled; m_screenshotEnabled=screenshotEnabled;
    const auto active=[=](PadButtons keys) {
        return (replayEnabled && keys.replay) || (screenshotEnabled && keys.screenshot);
    };
    m_hasBindings=active(legacy);
    for (auto it=m_bindings.cbegin();!m_hasBindings && it!=m_bindings.cend();++it) m_hasBindings=active(*it);
    for (int i=0;i<PadCount;++i) if (m_last[i]>=0) updateSlot(i);
    updateWorker();
}
void Gamepad::observe(bool on) {
    m_observe = on;
    if (!on) learn(false);
    updateWorker();
}
void Gamepad::learn(bool on) {
    m_learning = on;
    m_peak = 0; m_pad = -1;
    for (int i=0;i<PadCount;++i) m_shotLatches[i].armed = m_latches[i].armed = m_last[i] == 0;
    emit candidate(0);
}
void Gamepad::updateWorker() {
    const bool needed = m_observe || m_hasBindings;
    {
        QMutexLocker lock(&m_mutex);
        if (m_active == needed) return;
        ++m_generation;
        m_active = needed;
        m_wake.wakeAll();
    }
    m_last.fill(-1); m_latches = {}; m_shotLatches = {};
    m_ids={}; m_keys={}; m_activity={};
    if (needed && !isRunning()) start();
    emit detected();
}
void Gamepad::receive(int i,int held,unsigned generation) {
    // Slot-only samples (including XInput) still get a distinct identity.
    if (i<0 || i>=PadCount) return;
    const auto model=i<4?"xbox":i<8?"ps":"steam";
    receiveDevice(i,held,generation,QString::fromLatin1(model)+":"+QString::number(i%4+1));
}
void Gamepad::receiveDevice(int i,int held,unsigned generation,const QString& id) {
    if (generation!=m_generation || i<0 || i>=PadCount) return;
    const int previous=m_last[i];
    const bool joined=held>=0 && (previous<0 || m_ids[i]!=id);
    if (held<0 || joined) {
        if (held<0 && previous<0) return;
        // A new physical device may reuse a live slot without an intermediate
        // disconnected sample. Discard its predecessor's buttons and latch.
        if (m_pad==i) learn(true);
        m_last[i]=-1; m_activity[i]=0; m_ids[i].clear(); m_keys[i]={};
        m_latches[i]={}; m_shotLatches[i]={};
        if (held<0) { emit detected(); return; }
        m_ids[i]=id;
        updateSlot(i);
    }
    held &= PadButtons::supported(id.section(':',0,0));
    m_last[i]=held;
    const auto before=selectedDevice();
    const bool pressed=!joined && (held&~previous);
    // Releasing an older chord must not reclaim the active diagram.
    if (joined || (pressed && (m_pad<0 || m_pad==i))) m_activity[i]=++m_serial;
    if (joined || before!=selectedDevice() || (pressed && (m_observe || m_learning) && m_pad<0)) emit detected();
    if (!m_learning) {
        if (m_shotLatches[i].press(held,m_keys[i].screenshot)) emit screenshotRequested();
        if (m_latches[i].press(held,m_keys[i].replay)) emit saveRequested();
        return;
    }
    if (!held) {
        m_latches[i].armed=true;
        if (i==m_pad && m_peak) {
            const int result=m_peak;
            m_activity[i]=++m_serial;
            learn(false);
            emit learned(result);
        }
        return;
    }
    if (!m_latches[i].armed || (m_pad!=-1 && m_pad!=i)) return;
    m_pad=i;
    // Keep the largest set actually held together, not a series of button taps.
    if (qPopulationCount(unsigned(held))>=qPopulationCount(unsigned(m_peak))) {
        m_peak=held; emit candidate(held);
    }
}
void Gamepad::run() {
#ifdef Q_OS_WIN
    QElapsedTimer clock; clock.start();
    std::array<qint64,4> next{};
    std::array<int,PadCount> previous{};
    std::array<QString,PadCount> identities{};
    std::array<qint64,PadCount> changedAt{};
    std::array<bool,4> mirror{};
    std::unique_ptr<SteamPads> valve;
    std::unique_ptr<SonyPads> sony;
    unsigned generation = 0;
    QMutexLocker lock(&m_mutex);
    while (!m_exit) {
        if (!m_active) {
            lock.unlock(); valve.reset(); sony.reset(); lock.relock();
            if (!m_exit && !m_active) m_wake.wait(&m_mutex);
            continue;
        }
        if (generation != m_generation) {
            generation=m_generation; previous.fill(-1); next.fill(0); identities={};
            changedAt.fill(-1000); mirror.fill(false);
        }
        lock.unlock();
        if(!sony) sony=std::make_unique<SonyPads>();
        const qint64 now = clock.elapsed();
        if (!valve) valve=std::make_unique<SteamPads>();
        const auto report=[&](int i,int held,const QString& id) {
            if (held==previous[i] && (held<0 || identities[i]==id)) return;
            previous[i]=held; identities[i]=id; changedAt[i]=now;
            QMetaObject::invokeMethod(this,[this,i,held,id,generation]{
                receiveDevice(i,held,generation,id);
            },Qt::QueuedConnection);
        };
        bool online=valve->poll(now,[&](int slot,int held,const QString& id) {
            report(8+slot,held,id);
        });
        sony->refresh(now);
        for(int i=4;i<8;++i) {
            QString id;
            const int held=sony->read(i-4,id);
            online |= held>=0;
            report(i,held,id);
        }
        for (int i=0;i<4;++i) {
            if (now < next[i]) continue;
            XINPUT_STATE state{};
            int held = -1;
            if (XInputGetState(i, &state) == ERROR_SUCCESS) {
                online = true;
                const auto& pad = state.Gamepad;
                held = pad.wButtons & 0xf3ff;
                // Hysteresis for triggers held near their threshold.
                if (pad.bLeftTrigger >= (previous[i] > 0 && (previous[i]&65536) ? 80 : 140)) held |= 65536;
                if (pad.bRightTrigger >= (previous[i] > 0 && (previous[i]&131072) ? 80 : 140)) held |= 131072;
            } else next[i] = now + 1800 + 101*i;
            // Steam Input can echo a native press as a virtual Xbox event.
            // Ignore that chord until release, never throttle unrelated pads.
            if (held<=0) mirror[i]=false;
            if (held>0 && previous[i]<=0 && !mirror[i]) {
                for (int j=4;j<PadCount;++j)
                    if (previous[j]>0 && now-changedAt[j]<=40 && (previous[j]&PadButtons::commonMask)==held) {
                        mirror[i]=true; break;
                    }
            }
            if (mirror[i]) held=0;
            if (held==previous[i]) continue;
            previous[i] = held;
            QMetaObject::invokeMethod(this, [this,i,held,generation]{ receive(i,held,generation); }, Qt::QueuedConnection);
        }
        lock.relock();
        if (!m_exit && generation == m_generation) m_wake.wait(&m_mutex, online ? 16 : 200);
    }
#endif
}
}
