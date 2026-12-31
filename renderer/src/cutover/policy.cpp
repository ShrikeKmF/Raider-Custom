// Cut-over: Arma's own draws for a pass kind are dropped once the new renderer draws that kind, and
// what Arma then reads back from the GPU is answered so its logic keeps working.
// Which shaders belong to which pass kind comes from shader_table.json; a draw whose role is not
// known is never skipped.
#include "cutover/policy.h"
#include "cutover/cutover_internal.h"
#include "capture/recorder.h"
#include "core/config.h"
#include "viewmodes/view_state.h"
#include "hook/context_state.h"
#include "safety/safety.h"
#include "core/log.h"
#include <d3d11.h>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace rtg::cutover {
namespace detail {
std::atomic<bool> g_skipping{false};
}

namespace {
constexpr int kKinds = 15;
constexpr uint64_t kVisiblePixels = 4096;         // answer for an occlusion query with no earlier real result
constexpr uint32_t kMaxStagingPixels = 64 * 64;   // larger readbacks are screenshots or similar, not exposure

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_blocked[kKinds];
std::atomic<bool> g_keepQueried{true};
std::atomic<bool> g_answerStaging{true};
std::atomic<LuminanceProvider> g_luminance{nullptr};
std::atomic<uint64_t> g_skipped{0}, g_queriesAnswered{0}, g_mapsAnswered{0}, g_stagingLearned{0};

// A pass kind the renderer can never take over: the interface, readback-only work, and anything unidentified.
bool neverBlocked(PassKind k) {
    return k == PassKind::Unknown || k == PassKind::Ui || k == PassKind::ReadbackOnly || static_cast<int>(k) >= kKinds;
}

constexpr uint32_t kWarmUpFrames = 3;       // injected frames in a row before any draw is skipped
constexpr uint32_t kCoolDownFrames = 300;   // after a failure
constexpr uint32_t kUnblockFailures = 3;
constexpr uint32_t kTripFailures = 8;
constexpr uint32_t kForgetAfterFrames = 600;   // this many frames without a failure and earlier failures no longer count
constexpr uint64_t kActiveHoldMs = 2000;    // cutOverActive stays set through stand-downs shorter than this

std::atomic<InjectFn> g_inject{nullptr};
std::atomic<InjectReadyFn> g_ready{nullptr};
std::atomic<bool> g_armed{false};              // enabled, a pass kind is blocked, an inject function is set
std::atomic<bool> g_frameInjected{false};      // the inject function returned true in the frame being recorded
std::atomic<bool> g_frameSkipped{false};       // a draw was skipped in the frame being recorded
std::atomic<uint64_t> g_framesInjected{0}, g_failures{0};
// Present thread only:
uint32_t g_goodStreak = 0, g_coolDown = 0, g_recentFailures = 0, g_cleanFrames = 0;
uint64_t g_lastSkipTick = 0;
// Immediate context's thread only: the targets this frame's image went into (0 = not injected yet).
uint64_t g_injectedColor = 0, g_injectedDepth = 0;

void setSkipping(bool on) { detail::g_skipping.store(on, std::memory_order_release); }

bool injectNow(ID3D11DeviceContext* ctx, uint64_t frame, PassKind next) {
    InjectFn fn = g_inject.load(std::memory_order_acquire);
    if (fn && fn(ctx, frame, next)) {
        if (const hook::BoundState* bound = hook::boundState(ctx)) {
            g_injectedColor = bound->colorTargets[0];
            g_injectedDepth = bound->depthTarget;
        }
        g_frameInjected.store(true, std::memory_order_relaxed);
        return true;
    }
    // Refused: from here to the end of this frame Arma draws everything itself.
    setSkipping(false);
    return false;
}

void refreshSkipping() {
    bool any = false;
    for (const auto& b : g_blocked) any = any || b.load(std::memory_order_relaxed);
    const bool armed = any && g_enabled.load(std::memory_order_relaxed) && g_inject.load(std::memory_order_acquire) != nullptr;
    g_armed.store(armed, std::memory_order_release);
    if (!armed) {   // switching on waits for frameBegin
        setSkipping(false);
        runtimeFlags().cutOverActive.store(false, std::memory_order_relaxed);
    }
    // The new image goes in before the first main-view draw of any 3D pass kind, blocked or not: a blocked
    // draw into the main view is only skipped once the image that replaces it is in the targets.
    uint32_t kinds = 0;
    for (PassKind k : {PassKind::Opaque, PassKind::Terrain, PassKind::Vegetation, PassKind::Water, PassKind::Sky, PassKind::Clouds,
                       PassKind::Transparent, PassKind::Particles})
        kinds |= 1u << static_cast<int>(k);
    capture::setBeforePassCallback(armed ? &injectNow : nullptr, kinds);
}

// The player or the game asked for Arma's own image: not showing ours is then no failure.
bool standingDown() {
    if (!runtimeFlags().newImage.load(std::memory_order_relaxed) || !settings().cutOver.load(std::memory_order_relaxed)) return true;
    const std::shared_ptr<const FrameSnapshot> newest = frameExchange().latest();
    return !newest || !rendererHandles(*newest);
}

// At Present: judge the frame that just ended, then decide for the one starting, before any of its draws.
void frameBegin(uint64_t frame) {
    enforceForcedFlags();
    const bool injected = g_frameInjected.exchange(false, std::memory_order_relaxed);
    const bool skipped = g_frameSkipped.exchange(false, std::memory_order_relaxed);
    g_injectedColor = g_injectedDepth = 0;
    std::atomic<bool>& active = runtimeFlags().cutOverActive;
    if (!g_armed.load(std::memory_order_acquire)) {
        g_goodStreak = 0;
        setSkipping(false);
        active.store(false, std::memory_order_relaxed);
        return;
    }
    const bool standDown = standingDown();
    bool failed = false;
    if (injected) {
        g_framesInjected.fetch_add(1, std::memory_order_relaxed);
        ++g_goodStreak;
    } else {
        g_goodStreak = 0;
        failed = skipped && !standDown;
    }
    if (failed) {
        // Arma's draws for other targets (shadow maps, for one) were dropped and the image they belong to
        // never went in. Draws into the main view were not dropped: those wait for the injection.
        g_failures.fetch_add(1, std::memory_order_relaxed);
        ++g_recentFailures;
        g_cleanFrames = 0;
        g_coolDown = kCoolDownFrames;
        setSkipping(false);
        active.store(false, std::memory_order_relaxed);
        RTG_LOGW("cutover", "frame %llu: draws were skipped but the new image was not injected (failure %u); Arma draws everything again",
                 static_cast<unsigned long long>(frame - 1), g_recentFailures);
        if (g_recentFailures >= kTripFailures) {
            safety::trip(safety::OffReason::Crashed, "cut-over injection kept failing");
            return;
        }
        if (g_recentFailures == kUnblockFailures) {
            for (auto& b : g_blocked) b.store(false, std::memory_order_relaxed);
            refreshSkipping();
            RTG_LOGW("cutover", "injection failed %u times: every pass is unblocked until the renderer blocks again", kUnblockFailures);
        }
        return;
    }
    if (g_recentFailures && ++g_cleanFrames >= kForgetAfterFrames) g_recentFailures = g_cleanFrames = 0;
    if (g_coolDown) --g_coolDown;
    InjectReadyFn ready = g_ready.load(std::memory_order_acquire);
    const bool skip = !standDown && g_goodStreak >= kWarmUpFrames && g_coolDown == 0 && ready && ready(frame);
    setSkipping(skip);
    // What SQF acts on (object view distance): on while skipping, and held through any short pause that is
    // not a failure (map opened and closed, a glance through optics, an image one frame late, warm-up) so
    // the distance is not flipped back and forth. A failure drops it at once, above.
    const uint64_t now = GetTickCount64();
    if (skip) {
        g_lastSkipTick = now;
        active.store(true, std::memory_order_relaxed);
    } else if (now - g_lastSkipTick > kActiveHoldMs) {
        active.store(false, std::memory_order_relaxed);
    }
}

struct StagingCopy {
    std::vector<uint8_t> bytes;
    uint32_t rowPitch = 0, depthPitch = 0, format = 0, width = 0, height = 0;
};
// A staging texture cut-over may answer for: small, one mip, one slice, a format with a known layout.
bool answerable(const hook::ResourceRecord* rec) {
    return rec && rec->alive.load(std::memory_order_relaxed) && rec->kind == 1 && rec->usage == D3D11_USAGE_STAGING && rec->mips == 1 &&
           rec->depth == 1 && rec->height && rec->width * rec->height <= kMaxStagingPixels;
}
std::mutex g_stagingLock;   // readbacks are a handful per frame
std::unordered_map<void*, StagingCopy> g_staging;
// Copies from the session before this one. Arma may still be reading one it mapped just before the
// shutdown, so they are kept until the shutdown after that instead of being freed.
std::unordered_map<void*, StagingCopy> g_retiredStaging;

void writeLuminance(StagingCopy& c, float value) {
    // Only formats whose first channel is a float we can write without guessing an encoding.
    if (c.format != DXGI_FORMAT_R32_FLOAT && c.format != DXGI_FORMAT_R32G32B32A32_FLOAT) return;
    const uint32_t stride = c.format == DXGI_FORMAT_R32_FLOAT ? 4u : 16u;
    for (uint32_t y = 0; y < c.height; ++y)
        for (uint32_t x = 0; x < c.width; ++x) {
            const size_t at = static_cast<size_t>(y) * c.rowPitch + static_cast<size_t>(x) * stride;
            if (at + 4 <= c.bytes.size()) memcpy(c.bytes.data() + at, &value, 4);
        }
}

class Answers final : public hook::Listener {
public:
    uint32_t interests() const override {
        return hook::InterestReadbackAnswer | hook::InterestReadbackSeen | hook::InterestResourceReleased;
    }

    void onResourceReleased(void* resource) override {
        std::lock_guard<std::mutex> guard(g_stagingLock);
        g_staging.erase(resource);
    }

    // Not tied to skipping being on now: a query with a skipped draw inside it has a wrong answer whenever it is read.
    bool onGetData(ID3D11DeviceContext*, void* async, void* data, uint32_t size, int* hr) override {
        hook::QueryRecord* q = hook::liveQuery(async);
        if (!q || !q->tainted.load(std::memory_order_relaxed)) return false;   // untouched queries, timestamps included, are Arma's own
        if (q->type == D3D11_QUERY_OCCLUSION) {
            if (data && size >= sizeof(UINT64)) {
                const uint64_t last = q->lastGood.load(std::memory_order_relaxed);
                const UINT64 answer = last ? last : kVisiblePixels;
                memcpy(data, &answer, sizeof(answer));
            }
        } else if (q->type == D3D11_QUERY_OCCLUSION_PREDICATE) {
            if (data && size >= sizeof(BOOL)) {
                const BOOL answer = TRUE;
                memcpy(data, &answer, sizeof(answer));
            }
        } else {
            return false;
        }
        *hr = S_OK;
        g_queriesAnswered.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    bool onMapRead(ID3D11DeviceContext*, void* resource, void* mappedOut, int* hr) override {
        if (!detail::enabled() || !g_answerStaging.load(std::memory_order_relaxed)) return false;
        std::lock_guard<std::mutex> guard(g_stagingLock);
        auto found = g_staging.find(resource);
        if (found == g_staging.end()) return false;   // never seen before cut-over: Arma gets the real contents
        StagingCopy& copy = found->second;
        // The texture at this address must still be the one the copy was taken from. If its release was
        // missed and another took its place, Arma gets the real Map.
        const hook::ResourceRecord* rec = hook::liveResource(resource);
        if (!answerable(rec) || rec->width != copy.width || rec->height != copy.height || rec->format != copy.format) {
            g_staging.erase(found);
            return false;
        }
        float luminance = 0;
        if (LuminanceProvider provider = g_luminance.load(std::memory_order_acquire); provider && provider(&luminance)) writeLuminance(copy, luminance);
        auto* mapped = static_cast<D3D11_MAPPED_SUBRESOURCE*>(mappedOut);
        // The memory stays valid until this texture's next answered Map; Arma's Unmap is swallowed by the hook.
        mapped->pData = copy.bytes.data();
        mapped->RowPitch = copy.rowPitch;
        mapped->DepthPitch = copy.depthPitch;
        *hr = S_OK;
        g_mapsAnswered.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void onReadback(ID3D11DeviceContext*, int kind, void* object, const void* data, uint32_t subresource) override {
        // While nothing is skipped, what Arma reads is its own truth: remember it for later.
        if (kind != 1 || subresource != 0 || detail::enabled()) return;
        const hook::ResourceRecord* rec = hook::liveResource(object);
        if (!answerable(rec)) return;
        bool blocks = false;
        const uint32_t unit = hook::formatBytes(rec->format, &blocks);
        const auto* mapped = static_cast<const D3D11_MAPPED_SUBRESOURCE*>(data);
        if (!unit || blocks || !mapped->pData || mapped->RowPitch < rec->width * unit) return;
        const size_t bytes = static_cast<size_t>(mapped->RowPitch) * (rec->height - 1) + static_cast<size_t>(rec->width) * unit;
        std::lock_guard<std::mutex> guard(g_stagingLock);
        StagingCopy& copy = g_staging[object];
        if (copy.bytes.empty()) g_stagingLearned.fetch_add(1, std::memory_order_relaxed);
        copy.bytes.assign(static_cast<const uint8_t*>(mapped->pData), static_cast<const uint8_t*>(mapped->pData) + bytes);
        copy.rowPitch = mapped->RowPitch;
        copy.depthPitch = mapped->DepthPitch;
        copy.format = rec->format;
        copy.width = rec->width;
        copy.height = rec->height;
    }
};

Answers g_answers;
std::once_flag g_answersOnce;
}  // namespace

void setPassBlocked(PassKind kind, bool blocked) {
    if (blocked && neverBlocked(kind)) {
        RTG_LOGW("cutover", "pass kind %d cannot be blocked", static_cast<int>(kind));
        return;
    }
    if (static_cast<int>(kind) >= kKinds) return;
    g_blocked[static_cast<int>(kind)].store(blocked, std::memory_order_relaxed);
    refreshSkipping();
}

bool passBlocked(PassKind kind) {
    return static_cast<int>(kind) < kKinds && g_blocked[static_cast<int>(kind)].load(std::memory_order_relaxed);
}

bool shouldSkip(const DrawRecord&, PassKind pass) {
    return detail::enabled() && !neverBlocked(pass) && g_blocked[static_cast<int>(pass)].load(std::memory_order_relaxed);
}

void installReadbackAnswers() {
    std::call_once(g_answersOnce, [] {
        hook::addListener(&g_answers);
        capture::setFrameBeginCallback(&frameBegin);
    });
}

void setEnabled(bool on) {
    if (on && !safety::active()) on = false;
    if (g_enabled.exchange(on) == on) return;
    // The marker says "Arma's world was being changed by us": if it is still there at the next start,
    // the SQF side restores the player's view distance before anything else.
    safety::setCrashMarker(on);
    refreshSkipping();
    RTG_LOGI("cutover", on ? "cut-over on" : "cut-over off: Arma draws everything again");
}

bool enabled() { return g_enabled.load(std::memory_order_relaxed); }
void setKeepQueriedDraws(bool keep) { g_keepQueried.store(keep, std::memory_order_relaxed); }
void setAnswerStagingReads(bool on) { g_answerStaging.store(on, std::memory_order_relaxed); }
void setLuminanceProvider(LuminanceProvider fn) { g_luminance.store(fn, std::memory_order_release); }

void setInjectFunction(InjectFn fn) {
    g_inject.store(fn, std::memory_order_release);
    refreshSkipping();
}

void setInjectReadyFunction(InjectReadyFn fn) { g_ready.store(fn, std::memory_order_release); }

void reset() {
    setSkipping(false);
    runtimeFlags().cutOverActive.store(false, std::memory_order_relaxed);
    g_frameInjected.store(false, std::memory_order_relaxed);
    g_frameSkipped.store(false, std::memory_order_relaxed);
    g_goodStreak = g_coolDown = 0;
    g_injectedColor = g_injectedDepth = 0;
    std::lock_guard<std::mutex> guard(g_stagingLock);
    g_retiredStaging.clear();
    g_retiredStaging.swap(g_staging);
}
bool skippingNow() { return detail::enabled(); }

Stats stats() {
    Stats s;
    s.drawsSkipped = g_skipped.load(std::memory_order_relaxed);
    s.queriesAnswered = g_queriesAnswered.load(std::memory_order_relaxed);
    s.mapsAnswered = g_mapsAnswered.load(std::memory_order_relaxed);
    s.stagingLearned = g_stagingLearned.load(std::memory_order_relaxed);
    s.framesInjected = g_framesInjected.load(std::memory_order_relaxed);
    s.injectFailures = g_failures.load(std::memory_order_relaxed);
    return s;
}

namespace detail {
bool skipDraw(hook::ContextState& s, const DrawRecord& d, PassKind role) {
    // A draw recorded on a deferred context runs later, possibly in another frame, where nobody can
    // promise the new image is in: such draws are never skipped.
    if (s.deferred || !shouldSkip(d, role)) return false;
    const hook::BoundState& b = s.bound;
    if (b.colorTargets[0]) {
        // Something visible: only into the very targets this frame's image has already gone into.
        if (!g_injectedColor || b.colorTargets[0] != g_injectedColor || b.depthTarget != g_injectedDepth) return false;
    } else if (b.depthTarget && b.depthTarget == g_injectedDepth) {
        // Depth only, into the injected depth buffer: the image's depth is already there.
    } else {
        // Depth only, elsewhere: skipped by the frame's decision if the texture is shadow-like, that is, it
        // has existed for a whole frame and was never bound together with a colour target. The scene's own
        // depth buffer (a pre-pass before the injection point, or a new one after a render-scale change)
        // does not pass this test, so its draws stay.
        const hook::ResourceRecord* depth = hook::liveResource(reinterpret_cast<const void*>(b.depthTarget));
        const uint64_t since = depth ? depth->depthSince.load(std::memory_order_relaxed) : 0;
        if (!depth || depth->depthWithColor.load(std::memory_order_relaxed) || !since || since >= capture::currentFrame()) return false;
    }
    bool queryOpen = false;
    for (hook::QueryRecord* q : s.openQueries) queryOpen = queryOpen || q;
    if (queryOpen) {
        if (g_keepQueried.load(std::memory_order_relaxed)) return false;
        for (hook::QueryRecord* q : s.openQueries)
            if (q) q->tainted.store(true, std::memory_order_relaxed);
    }
    // Counted without a lock prefix: only an approximate total is needed, and this is the draw path.
    g_skipped.store(g_skipped.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    if (!g_frameSkipped.load(std::memory_order_relaxed)) g_frameSkipped.store(true, std::memory_order_relaxed);
    return true;
}
}  // namespace detail

}  // namespace rtg::cutover
