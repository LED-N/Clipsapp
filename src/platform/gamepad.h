#pragma once
#include "core/config.h"
#include <QObject>
#include <QByteArrayView>
#include <QThread>
#include <QWaitCondition>
#include <QMutex>
#include <array>

namespace clipsapp {
// A session starts disarmed. An already held combination (e.g. on reconnection)
// must be released first. Do not retrigger as individual fingers are lifted.
struct PadLatch {
    bool armed = false;
    bool press(int held, int binding) {
        if (held < 0 || !binding) { armed = false; return false; }
        if (!(held & binding)) armed = true;
        if (!armed || (held & binding) != binding) return false;
        armed = false;
        return true;
    }
};
class Gamepad final : public QThread {
    Q_OBJECT
public:
    explicit Gamepad(QObject* parent);
    ~Gamepad() override;
    static QString describe(int buttons, bool sony=false);
    static int sonyMask(unsigned buttons, unsigned pov);
    static int steamMask(QByteArrayView report);
    bool showingSteam() const;
    bool steamConnected() const;
    bool showingSony() const;
    bool showingDualShock() const;
    QString deviceNames() const;
    // XInput exposes only a player index. Sony and Valve expose instance IDs.
    QString activeId() const;
    QStringList devices() const;
    void setBindings(const AppConfig& config,bool replayEnabled,bool screenshotEnabled);
    void observe(bool on);
    void learn(bool on);
    bool learning() const { return m_learning; }
    int connected() const;
signals:
    void saveRequested();
    void screenshotRequested();
    void detected();
    void candidate(int mask);
    void learned(int mask);
private:
    void run() override;
    void updateWorker();
    Q_INVOKABLE void receive(int index, int held, unsigned generation);
    Q_INVOKABLE void receiveDevice(int index, int held, unsigned generation, const QString& id);
    QMutex m_mutex;
    QWaitCondition m_wake;
    bool m_active = false, m_exit = false;
    unsigned m_generation = 0;
    bool m_observe = false, m_learning = false;
    PadBindings m_bindings;
    PadButtons m_legacy;
    bool m_replayEnabled=false, m_screenshotEnabled=false, m_hasBindings=false;
    int m_pad = -1, m_peak = 0;
    // Four XInput slots, four DirectInput (Sony) slots and four Valve HID slots.
    static constexpr int PadCount=12;
    int selectedDevice() const;
    void updateSlot(int index);
    std::array<int,PadCount> m_last{};
    std::array<QString,PadCount> m_ids{};
    std::array<PadButtons,PadCount> m_keys{};
    std::array<quint64,PadCount> m_activity{};
    quint64 m_serial=0;
    std::array<PadLatch,PadCount> m_latches{}, m_shotLatches{};
};
}
