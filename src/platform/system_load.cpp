#include "system_load.h"
#include "core/i18n.h"
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#ifdef Q_OS_WIN
#include "platform/windows_process.h"
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <vector>
#endif
namespace clipsapp {
namespace {
#ifdef Q_OS_WIN
quint64 ticks(const FILETIME& time) { return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime; }
// Two looks at the machine, some time apart: the load is what happened between them.
class Meter {
public:
    Meter() {
        if (PdhOpenQueryW(nullptr, 0, &m_query) == ERROR_SUCCESS) {
            // One counter per program and per engine of each card: « pid_1234_luid_…_phys_0_eng_0_engtype_3D ».
            if (PdhAddEnglishCounterW(m_query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &m_engines) != ERROR_SUCCESS) m_engines = nullptr;
            PdhCollectQueryData(m_query);
        }
        FILETIME idle, kernel, user; if (GetSystemTimes(&idle, &kernel, &user)) { m_idle = ticks(idle); m_busy = ticks(kernel) + ticks(user); }
    }
    ~Meter() { if (m_query) PdhCloseQuery(m_query); }
    MachineLoad read() {
        MachineLoad load;
        FILETIME idle, kernel, user;
        if (GetSystemTimes(&idle, &kernel, &user)) {
            // The kernel's time holds the idle time.
            const quint64 nowIdle = ticks(idle), nowBusy = ticks(kernel) + ticks(user), all = nowBusy - m_busy;
            if (all > 0) load.processor = int(std::clamp<qint64>(qRound64(100.0 * double(all - (nowIdle - m_idle)) / double(all)), 0, 100));
            m_idle = nowIdle; m_busy = nowBusy;
        }
        MEMORYSTATUSEX memory{}; memory.dwLength = sizeof(memory); if (GlobalMemoryStatusEx(&memory)) load.memory = int(memory.dwMemoryLoad);
        if (!m_query || !m_engines || PdhCollectQueryData(m_query) != ERROR_SUCCESS) return load;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(m_engines, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_STATUS(PDH_MORE_DATA) || !bytes) return load;
        std::vector<char> buffer(bytes); auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        if (PdhGetFormattedCounterArrayW(m_engines, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) return load;
        // A card is as busy as the busiest of its engines of a kind, all programs added on each engine.
        QHash<QString, double> drawing, encoding; QHash<unsigned long, double> programs;
        for (DWORD index = 0; index < count; ++index) {
            if (items[index].FmtValue.CStatus != ERROR_SUCCESS && items[index].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
            const auto name = QString::fromWCharArray(items[index].szName); const double value = items[index].FmtValue.doubleValue;
            const int kind = name.indexOf(QLatin1String("_engtype_")), card = name.indexOf(QLatin1String("_luid_")); if (kind < 0 || card < 0 || !name.startsWith(QLatin1String("pid_"))) continue;
            const auto engine = name.mid(card, kind - card); const auto type = name.mid(kind + 9);
            if (type == QLatin1String("3D")) { drawing[engine] += value; programs[name.mid(4, card - 4).toULong()] += value; }
            else if (type == QLatin1String("VideoEncode")) encoding[engine] += value;
        }
        const auto busiest = [](const QHash<QString, double>& engines) { double most = 0; for (const double value : engines) most = std::max(most, value); return int(std::clamp<qint64>(qRound64(most), 0, 100)); };
        load.graphics = busiest(drawing); load.encoder = busiest(encoding);
        unsigned long top = 0; double most = 0; for (auto item = programs.cbegin(); item != programs.cend(); ++item) if (item.value() > most) { most = item.value(); top = item.key(); }
        if (top && most >= 5) { load.graphicsTop = int(std::clamp<qint64>(qRound64(most), 0, 100)); const auto path = processPath(top); load.graphicsTopName = path.isEmpty() ? trText("un programme protégé") : QFileInfo(path).completeBaseName(); }
        return load;
    }
private:
    PDH_HQUERY m_query = nullptr; PDH_HCOUNTER m_engines = nullptr; quint64 m_idle = 0, m_busy = 0;
};
#else
class Meter { public: MachineLoad read() { return {}; } };
#endif
}
struct LoadWatch::Impl {
    using Clock = std::chrono::steady_clock;
    mutable std::mutex mutex; mutable std::condition_variable wake; bool stopping = false; mutable Clock::time_point neededUntil{};
    MachineLoad load; Clock::time_point lookedAt{}; std::thread thread;
};
LoadWatch::LoadWatch(int periodMs) : m_impl(std::make_unique<Impl>()) {
    m_impl->thread = std::thread([impl = m_impl.get(), period = std::chrono::milliseconds(std::max(500, periodMs))] {
        std::unique_lock lock(impl->mutex);
        for (;;) {
            impl->wake.wait(lock, [impl] { return impl->stopping || Impl::Clock::now() < impl->neededUntil; });
            if (impl->stopping) return;
            // A first look to start from, then one per period while the load is still wanted.
            lock.unlock(); Meter meter; lock.lock();
            while (!impl->wake.wait_for(lock, period, [impl] { return impl->stopping; })) {
                lock.unlock(); const auto load = meter.read(); lock.lock(); impl->load = load; impl->lookedAt = Impl::Clock::now();
                if (Impl::Clock::now() >= impl->neededUntil) break;
            }
            if (impl->stopping) return;
        }
    });
}
LoadWatch::~LoadWatch() { { std::lock_guard lock(m_impl->mutex); m_impl->stopping = true; } m_impl->wake.notify_all(); m_impl->thread.join(); }
void LoadWatch::need() const { { std::lock_guard lock(m_impl->mutex); m_impl->neededUntil = Impl::Clock::now() + std::chrono::seconds(12); } m_impl->wake.notify_all(); }
MachineLoad LoadWatch::latest() const { std::lock_guard lock(m_impl->mutex); return Impl::Clock::now() - m_impl->lookedAt <= std::chrono::seconds(15) ? m_impl->load : MachineLoad{}; }
MachineLoad measureLoad(int milliseconds) { Meter meter; std::this_thread::sleep_for(std::chrono::milliseconds(std::max(100, milliseconds))); return meter.read(); }
}
