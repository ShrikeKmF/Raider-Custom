// CPU time per thread spent in the renderer's own work (render thread and job workers).
// Jono's requirement is "fully multicore": this is how we show the work really is spread out.
#pragma once
#include <cstdint>

namespace rtg::render {

constexpr uint32_t kMaxTrackedThreads = 64;

// Adds the time between construction and destruction to the calling thread's total for this frame.
struct ScopedThreadTime {
    ScopedThreadTime();
    ~ScopedThreadTime();
    ScopedThreadTime(const ScopedThreadTime&) = delete;
    ScopedThreadTime& operator=(const ScopedThreadTime&) = delete;
private:
    double start_;
};

// Moves this frame's totals into out[] (milliseconds, one entry per thread that did work) and
// starts a new frame. Returns the number of entries.
uint32_t takeThreadTimes(double* out, uint32_t maxEntries);

}  // namespace rtg::render
