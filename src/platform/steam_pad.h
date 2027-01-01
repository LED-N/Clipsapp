#pragma once
#include <QtGlobal>
#include <QString>
#include <functional>
#include <memory>

namespace clipsapp {
// Passive input on the shared Valve gamepad collection. The worker never
// changes a Steam setting, claims an input exclusively or sends a HID report.
class SteamPads {
public:
    SteamPads();
    ~SteamPads();
    using Sample=std::function<void(int index,int buttons,const QString& id)>;
    bool poll(qint64 now,const Sample& emitSample);
private:
    struct State;
    std::unique_ptr<State> m;
};
}
