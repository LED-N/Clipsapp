#pragma once
#include "core/capture_pace.h"
#include <memory>
namespace clipsapp {
// How busy the processor, the memory and the graphics cards are, looked at by a thread of its own:
// the capture asks for the last answer and never waits for one. Looking costs a little (the cards
// are asked program by program), so nothing is looked at until need() is called, and then only for
// some seconds after its last call: a capture that loses nothing pays nothing.
// The graphics figures are those of the Task Manager (Windows 10 1709 and later); -1 without them.
class LoadWatch {
public:
    explicit LoadWatch(int periodMs = 2000);
    ~LoadWatch();
    LoadWatch(const LoadWatch&) = delete;
    LoadWatch& operator=(const LoadWatch&) = delete;
    // The load matters from now on, for the next twelve seconds.
    void need() const;
    // The last load looked at; nothing known when it is older than fifteen seconds.
    MachineLoad latest() const;
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
// The same, measured once over this long, for a diagnostic asked while nothing watches. Blocks meanwhile.
MachineLoad measureLoad(int milliseconds = 1000);
}
