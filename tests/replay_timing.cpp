#include "core/replay_buffer.h"
#include <chrono>
#include <cstdio>
#include <vector>
#include <algorithm>
using namespace clipsapp;
using Clock = std::chrono::steady_clock;
static double micros(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}
// Metadata only. Build with BASELINE for the original synchronous snapshot,
// otherwise measure the capture lock and the export worker separately.
int main() {
    for (int seconds : {30, 120, 600}) {
        ReplayBuffer buffer(seconds * 1000000LL, 1024LL * 1024 * 1024);
        const QByteArray payload(64, 'x');
        int audio = 0;
        auto push = [&](int stream, qint64 time, bool key) {
            EncodedPacket p;
            p.stream = stream; p.ptsUs = p.dtsUs = time;
            p.durationUs = stream ? 21333 : 6944;
            p.keyframe = key; p.data = payload;
            buffer.push(std::move(p));
        };
        for (int frame = 0; frame < 144 * seconds; ++frame) {
            const auto time = frame * 1000000LL / 144;
            push(0, time, frame % 288 == 0);
            while (audio * 1024000000LL / 48000 <= time) {
                for (int i = 1; i <= 3; ++i) push(i, audio * 1024000000LL / 48000, false);
                ++audio;
            }
        }
        std::vector<double> locked, total;
        int packets = 0;
        for (int i = 0; i < 12; ++i) {
            auto start = Clock::now();
#ifdef BASELINE
            auto result = buffer.snapshot();
            auto capture = micros(start);
#else
            auto window = buffer;
            auto capture = micros(start);
            auto result = window.snapshot();
#endif
            auto elapsed = micros(start);
            if (i) { locked.push_back(capture); total.push_back(elapsed); }
            packets = int(result.packets.size());
            if (!packets) return 1;
        }
        std::sort(locked.begin(), locked.end()); std::sort(total.begin(), total.end());
        std::printf("%d s, %d packets, median lock work %.2f us, total %.2f us\n",
                    seconds, packets, locked[5], total[5]);
    }
}
