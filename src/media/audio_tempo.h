#pragma once
#include <memory>

namespace clipsapp {
// Pitch-preserving stereo preview. The normal speed path bypasses this filter.
class AudioTempo final {
public:
    explicit AudioTempo(double speed);
    ~AudioTempo();
    void push(const float* stereo, int frames);
    // 0 needs more input, -1 reached the end of the filtered stream.
    int read(float* stereo, int frames);
private:
    struct State;
    std::unique_ptr<State> m;
};
}
