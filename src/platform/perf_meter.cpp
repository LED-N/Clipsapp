#include "perf_meter.h"
#include <QElapsedTimer>
#include <QHash>
#include <QFileInfo>
#include <QJsonArray>
#include <cmath>
#include <vector>
#ifdef Q_OS_WIN
#include "windows_process.h"
#include <windows.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#endif

namespace clipsapp {
void EncoderShare::add(double percent, bool ours, const QString& executable) {
    if (!std::isfinite(percent) || percent <= 0) return;
    if (ours) { app += percent; return; }
    const auto name = QFileInfo(executable).fileName().toLower();
    if (name.isEmpty()) unknown += percent;
    else if (name == "discord.exe" || name == "discordcanary.exe" || name == "discordptb.exe" || name == "discorddevelopment.exe") discord += percent;
    else other += percent;
}
static double rounded(double value) { return std::round(value * 100.0) / 100.0; }
QJsonObject EncoderShare::json() const {
    return {{"perf",rounded(app)},{"discord",rounded(discord)},{"other",rounded(other)},
        {"unknown",rounded(unknown)},{"total",rounded(app + discord + other + unknown)}};
}
#ifdef Q_OS_WIN
namespace {
quint64 ticks(FILETIME t) { return (quint64(t.dwHighDateTime) << 32) + t.dwLowDateTime; }
quint64 cpuTime(bool thread) {
    FILETIME a{}, b{}, kernel{}, user{};
    if (thread) GetThreadTimes(GetCurrentThread(), &a, &b, &kernel, &user);
    else GetProcessTimes(GetCurrentProcess(), &a, &b, &kernel, &user);
    return ticks(kernel) + ticks(user);
}
template<class F> bool visitValues(PDH_HCOUNTER counter, F visit) {
    if (!counter) return false;
    DWORD size = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA || !size || size > 16777216) return false;
    std::vector<char> bytes(size);
    auto values = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(bytes.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, values) != ERROR_SUCCESS) return false;
    bool valid = false;
    for (DWORD i = 0; i < count; ++i) {
        const auto& item = values[i];
        if (item.FmtValue.CStatus != ERROR_SUCCESS && item.FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
        if (!item.szName || !std::isfinite(item.FmtValue.doubleValue) || item.FmtValue.doubleValue < 0) continue;
        visit(QString::fromWCharArray(item.szName), item.FmtValue.doubleValue);
        valid = true;
    }
    return valid;
}
}
struct PerfMeter::Impl {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engines = nullptr, dedicated = nullptr;
    QElapsedTimer clock;
    quint64 cpu = 0, worker = 0, idle = 0, capacity = 0;
    IO_COUNTERS io{};
    bool hadIo = false;
    Impl() {
        if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
            if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engines) != ERROR_SUCCESS) engines = nullptr;
            if (PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &dedicated) != ERROR_SUCCESS) dedicated = nullptr;
            PdhCollectQueryData(query);
        }
        baseline();
    }
    ~Impl() { if (query) PdhCloseQuery(query); }
    void baseline() {
        clock.start(); cpu = cpuTime(false); worker = cpuTime(true);
        FILETIME a{}, k{}, u{};
        if (GetSystemTimes(&a,&k,&u)) { idle = ticks(a); capacity = ticks(k) + ticks(u); }
        else capacity = 0;
        hadIo = GetProcessIoCounters(GetCurrentProcess(), &io);
    }
    QJsonObject read() {
        QJsonObject out;
        const auto self = GetCurrentProcessId();
        auto pidPrefix = QStringLiteral("pid_%1_").arg(self);
        if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            QHash<QString,EncoderShare> encoders;
            QHash<QString,double> render;
            double own3d = 0;
            bool saw3d = false;
            const bool available = visitValues(engines, [&](const QString& name, double value) {
                const auto kind = name.indexOf("_engtype_"), start = name.indexOf("_luid_");
                if (!name.startsWith("pid_") || start < 5 || kind <= start) return;
                const auto type = name.mid(kind + 9).section('#', 0, 0);
                if (type != "VideoEncode" && type != "3D") return;
                const auto key = name.mid(start, kind - start);
                const auto pid = name.mid(4, start - 4).toULong();
                if (type == "3D") {
                    saw3d = true; render[key] += value;
                    if (pid == self) own3d = std::max(own3d, value);
                } else {
                    auto& shares = encoders[key];
                    if (value > 0) shares.add(value, pid == self, pid == self ? QString() : processPath(pid));
                }
            });
            out["gpuCounters"] = available;
            if (saw3d) {
                out["perf3dPct"] = rounded(own3d);
                out["system3dPct"] = rounded(*std::max_element(render.cbegin(), render.cend()));
            }
            if (!encoders.isEmpty()) {
                QJsonArray rows;
                for (auto it = encoders.cbegin(); it != encoders.cend(); ++it) {
                    auto row = it.value().json();
                    row["engine"] = it.key();
                    rows.append(row);
                }
                out["videoEncodePct"] = rows;
            }
            double bytes = 0;
            bool matched = false;
            visitValues(dedicated, [&](const QString& name, double value) {
                if (name.startsWith(pidPrefix)) { matched = true; bytes += value; }
            });
            if (matched) out["perfDedicatedBytes"] = bytes;
        } else out["gpuCounters"] = false;
        PROCESS_MEMORY_COUNTERS_EX info{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info))) {
            out["perfWorkingSetBytes"] = qint64(info.WorkingSetSize);
            out["perfPrivateBytes"] = qint64(info.PrivateUsage);
        }
        IO_COUNTERS now{};
        if (GetProcessIoCounters(GetCurrentProcess(), &now) && hadIo) {
            out["perfReadBytes"] = qint64(now.ReadTransferCount - io.ReadTransferCount);
            out["perfWrittenBytes"] = qint64(now.WriteTransferCount - io.WriteTransferCount);
        }
        FILETIME a{}, k{}, u{};
        auto end = cpuTime(false), endWorker = cpuTime(true);
        if (GetSystemTimes(&a,&k,&u) && capacity && ticks(k) + ticks(u) > capacity) {
            const auto delta = double(ticks(k) + ticks(u) - capacity);
            out["systemCpuPct"] = rounded(std::clamp(100.0 - 100.0 * (ticks(a) - idle) / delta, 0.0, 100.0));
            if (end >= cpu) out["perfCpuPct"] = rounded(100.0 * (end - cpu) / delta);
            if (endWorker >= worker) out["monitorThreadCpuPct"] = rounded(100.0 * (endWorker - worker) / delta);
        }
        out["intervalMs"] = clock.elapsed();
        baseline();
        return out;
    }
};
#else
struct PerfMeter::Impl { QJsonObject read() { return {}; } };
#endif
PerfMeter::PerfMeter() : d(std::make_unique<Impl>()) {}
PerfMeter::~PerfMeter() = default;
QJsonObject PerfMeter::sample() { return d->read(); }
}
