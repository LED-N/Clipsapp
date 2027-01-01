#include "core/replay_buffer.h"
#include <chrono>
#include <cstdio>
#include <random>
#include <windows.h>
#include <psapi.h>
using namespace clipsapp;
// Repeatable eight-second replay. Alternate low and high bitrate passages,
// retire complete GOPs and measure the same encoded packet sizes in each run.
int main(int argc, char**) {
    const bool paged = argc > 1;
    ReplayBuffer buffer(8000000, 384LL << 20);
    VideoPages pages;
    std::mt19937 random(17);
    const QByteArray data(600000, 'x');
    const auto start = std::chrono::steady_clock::now();
    qint64 maxBuffer = 0;
    int pooled = 0;
    for (int i=0; i<144*64; ++i) {
        EncodedPacket p;
        p.ptsUs = p.dtsUs = i*1000000LL/144;
        p.durationUs = 6944;
        p.keyframe = i%288 == 0;
        const int length = p.keyframe ? 530000 : (i/144/8%2 ? 11000 : 40000) + int(random()%90000);
        if (paged) pages.store(p,data.constData(),length);
        else p.data = QByteArray(data.constData(),length);
        if (p.file) ++pooled;
        buffer.push(std::move(p));
        maxBuffer = std::max(maxBuffer, buffer.bytes());
    }
    const auto elapsed = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    PROCESS_MEMORY_COUNTERS counters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return 1;
    std::printf("paged=%d pooled=%d peakMiB=%.2f bufferMiB=%.2f elapsedMs=%.2f\n",paged,pooled,
        counters.PeakWorkingSetSize/1048576.,maxBuffer/1048576.,elapsed);
}
