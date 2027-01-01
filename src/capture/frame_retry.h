#pragma once
#include <QtGlobal>
#include <algorithm>
namespace clipsapp {
inline bool frameRetryEnabled(int fps) {
    if (fps < 60) return false;
    return qEnvironmentVariableIsSet("CLIPSAPP_PERF_FRAME_RETRY")
        ? qEnvironmentVariableIntValue("CLIPSAPP_PERF_FRAME_RETRY") == 1 : fps == 60;
}
// One extra read on an isolated empty WGC poll, never
// a spinning wait. All durations here are in microseconds.
class FrameRetry {
public:
    explicit FrameRetry(int fps, bool requested)
        : enabled(requested && fps >= 60), budget(1000000 / std::max(1, fps)) {}
    void submitted(bool fresh, bool missed, qint64 work) {
        if (missed || work >= budget * 3 / 4) cooldown = 30;
        else if (cooldown > 0) --cooldown;
        streak = fresh ? std::min(streak + 1, 3) : 0;
    }
    int waitUs(qint64 late) const {
        if (!enabled || cooldown || streak < 3 || late < 0) return 0;
        const auto limit = std::min(850, budget / 6);
        if (late >= limit - 100) return 0;
        return std::min(350, limit - int(late));
    }
    void completed(bool recovered, qint64 elapsed) {
        streak = 0;
        if (elapsed > budget / 4) cooldown = 30;
        else if (!recovered) cooldown = 8;
    }
private:
    const bool enabled;
    const int budget;
    int streak = 0, cooldown = 0;
};
}
