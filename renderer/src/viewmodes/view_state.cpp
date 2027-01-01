// Package 10: decides per frame whether the new renderer may replace Arma's image.
// SQF works out the view mode (fn_frame.sqf) and sends it with "frame"; this side only trusts it
// while it is fresh, and says no to every mode that has not been finished and switched on.
#include "viewmodes/view_state.h"
#include "core/log.h"
#include <atomic>

namespace rtg {
namespace {

constexpr int kModeCount = static_cast<int>(ViewMode::Unknown) + 1;
// How many captured frames may pass without a new "frame" call before the script state counts as stale.
// One or two happen normally (script and render frames are not locked together); more means a loading
// screen, the main menu or a frozen script.
constexpr uint64_t kStaleFrames = 3;

struct State {
    std::atomic<bool> ready[kModeCount];
    std::atomic<uint64_t> fallbacks[kModeCount];
    std::atomic<int> lastMode{static_cast<int>(ViewMode::Loading)};
    // Freshness tracking: the last script frame number seen, and the captured frame it first came with.
    std::atomic<uint32_t> scriptFrameNo{0};
    std::atomic<uint64_t> seenAtFrame{0};
    std::atomic<uint64_t> lastCountedFrame{UINT64_MAX};
    State() {
        for (int i = 0; i < kModeCount; ++i) { ready[i].store(false); fallbacks[i].store(0); }
        ready[static_cast<int>(ViewMode::World)].store(true);   // level 1 starts with the plain first/third-person view only
    }
};
State& state() {
    static State s;
    return s;
}

bool scriptStateFresh(const FrameSnapshot& f) {
    State& s = state();
    if (f.script.frameNo != s.scriptFrameNo.load(std::memory_order_relaxed)) {
        s.scriptFrameNo.store(f.script.frameNo, std::memory_order_relaxed);
        s.seenAtFrame.store(f.frameNumber, std::memory_order_relaxed);
        return f.script.frameNo != 0;
    }
    const uint64_t seenAt = s.seenAtFrame.load(std::memory_order_relaxed);
    // Asked again about the same or an older captured frame: same answer as before.
    if (f.frameNumber <= seenAt) return f.script.frameNo != 0;
    return f.script.frameNo != 0 && f.frameNumber - seenAt <= kStaleFrames;
}

}  // namespace

const char* viewModeName(ViewMode m) {
    static const char* const names[kModeCount] = {"world", "optics", "nightVision", "thermal", "map", "briefing", "zeus",
                                                  "eden", "arsenal", "spectator", "loading", "pip", "mirror", "unknown"};
    const int i = static_cast<int>(m);
    return (i >= 0 && i < kModeCount) ? names[i] : "unknown";
}

ViewMode viewModeOf(const FrameSnapshot& f) {
    if (!scriptStateFresh(f)) return ViewMode::Loading;
    const int v = f.script.viewMode;
    if (v < 0 || v >= kModeCount) return ViewMode::Unknown;
    return static_cast<ViewMode>(v);
}

bool modeReady(ViewMode m) {
    const int i = static_cast<int>(m);
    return i >= 0 && i < kModeCount && state().ready[i].load(std::memory_order_relaxed);
}

void setModeReady(ViewMode m, bool ready) {
    const int i = static_cast<int>(m);
    // Loading and Unknown can never be ready: there is nothing trustworthy to render from.
    if (i < 0 || i >= kModeCount || m == ViewMode::Loading || m == ViewMode::Unknown) return;
    if (state().ready[i].exchange(ready) != ready) RTG_LOGI("viewmode", "%s: %s", viewModeName(m), ready ? "handled by the new renderer" : "falls back to Arma");
}

bool rendererHandles(const FrameSnapshot& f) {
    State& s = state();
    const ViewMode mode = viewModeOf(f);
    const int i = static_cast<int>(mode);
    const int previous = s.lastMode.exchange(i, std::memory_order_relaxed);
    if (previous != i) RTG_LOGI("viewmode", "%s -> %s", viewModeName(static_cast<ViewMode>(previous)), viewModeName(mode));
    // A camera we cannot trust is a wrong image, which is worse than Arma's own image.
    const bool cameraUsable = f.script.fovY > 0.001f && f.script.fovY < 3.2f;
    const bool handles = modeReady(mode) && cameraUsable;
    if (!handles && s.lastCountedFrame.exchange(f.frameNumber, std::memory_order_relaxed) != f.frameNumber) {
        s.fallbacks[i].fetch_add(1, std::memory_order_relaxed);
    }
    return handles;
}

ViewMode lastViewMode() { return static_cast<ViewMode>(state().lastMode.load(std::memory_order_relaxed)); }

uint64_t fallbackFrames(ViewMode m) {
    const int i = static_cast<int>(m);
    return (i >= 0 && i < kModeCount) ? state().fallbacks[i].load(std::memory_order_relaxed) : 0;
}

}  // namespace rtg
