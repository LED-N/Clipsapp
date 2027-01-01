#pragma once
#include <array>
#include <condition_variable>
#include <mutex>
#include <utility>

namespace clipsapp {
// Single producer and single consumer. Slots own reusable AVFrame headers.
// Only exchange references under the lock. Encoding never holds the mutex.
template<class T, size_t Capacity = 2>
class FrameQueue {
    static_assert(Capacity > 0);
    std::array<T, Capacity> slots_;
    size_t head = 0, count = 0;
    bool closed = false;
    std::mutex mutex;
    std::condition_variable ready;
public:
    static constexpr int capacity = int(Capacity);
    // Keep the most recent frames if the encoder stalls for more than the
    // queue can absorb. The consumer sees the gap in the capture sequence.
    bool push(T& item) {
        std::unique_lock lock(mutex);
        if (closed) return false;
        if (count == Capacity) {
            head = (head + 1) % Capacity;
            --count;
        }
        using std::swap;
        swap(item, slots_[(head + count) % Capacity]);
        ++count;
        lock.unlock();
        ready.notify_one();
        return true;
    }
    bool take(T& item) {
        std::unique_lock lock(mutex);
        ready.wait(lock, [&] { return closed || count; });
        if (!count) return false;
        using std::swap;
        swap(item, slots_[head]);
        head = (head + 1) % Capacity;
        --count;
        return true;
    }
    void finish() {
        { std::lock_guard lock(mutex); closed = true; }
        ready.notify_one();
    }
};
}
