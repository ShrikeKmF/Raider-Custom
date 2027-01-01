#include "render/thread_stats.h"
#include "d3d12/shell_util.h"

#include <windows.h>
#include <atomic>

namespace rtg::render {
namespace {
struct Slot {
    std::atomic<uint32_t> threadId{0};
    std::atomic<int64_t> micros{0};
};
Slot g_slots[kMaxTrackedThreads];

Slot* slotForThisThread() {
    thread_local Slot* mine = nullptr;
    if (mine) return mine;
    const uint32_t id = GetCurrentThreadId();
    for (Slot& s : g_slots) {
        uint32_t expected = 0;
        if (s.threadId.load() == id || s.threadId.compare_exchange_strong(expected, id)) {
            mine = &s;
            return mine;
        }
    }
    return nullptr;   // more threads than slots: their time is not reported
}
}  // namespace

ScopedThreadTime::ScopedThreadTime() : start_(shell::nowMs()) {}
ScopedThreadTime::~ScopedThreadTime() {
    if (Slot* s = slotForThisThread()) s->micros.fetch_add(static_cast<int64_t>((shell::nowMs() - start_) * 1000.0));
}

uint32_t takeThreadTimes(double* out, uint32_t maxEntries) {
    uint32_t n = 0;
    for (Slot& s : g_slots) {
        if (s.threadId.load() == 0) continue;
        const int64_t us = s.micros.exchange(0);
        if (us > 0 && n < maxEntries) out[n++] = static_cast<double>(us) / 1000.0;
    }
    return n;
}

}  // namespace rtg::render
