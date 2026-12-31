// Cut-over: Arma's own draws for a pass kind are dropped once the new renderer draws that kind, and
// what Arma then reads back from the GPU is answered so its logic keeps working.
// Which shaders belong to which pass kind comes from shader_table.json; a draw whose role is not
// known is never skipped.
#include "cutover/policy.h"
#include "cutover/cutover_internal.h"
#include "capture/recorder.h"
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

std::atomic<InjectFn> g_inject{nullptr};

void injectNow(ID3D11DeviceContext* ctx, uint64_t frame, PassKind next) {
    if (InjectFn fn = g_inject.load(std::memory_order_acquire)) fn(ctx, frame, next);
}

void refreshSkipping() {
    bool any = false;
    for (const auto& b : g_blocked) any = any || b.load(std::memory_order_relaxed);
    const bool skipping = any && g_enabled.load(std::memory_order_relaxed);
    detail::g_skipping.store(skipping, std::memory_order_release);
    // The 3D pass kinds Arma still draws itself: the first of them each frame is where the new image goes in.
    uint32_t remaining = 0;
    for (PassKind k : {PassKind::Opaque, PassKind::Terrain, PassKind::Vegetation, PassKind::Water, PassKind::Sky, PassKind::Clouds,
                       PassKind::Transparent, PassKind::Particles})
        if (!g_blocked[static_cast<int>(k)].load(std::memory_order_relaxed)) remaining |= 1u << static_cast<int>(k);
    const bool inject = skipping && g_inject.load(std::memory_order_acquire) != nullptr;
    capture::setBeforePassCallback(inject ? &injectNow : nullptr, remaining);
}

struct StagingCopy {
    std::vector<uint8_t> bytes;
    uint32_t rowPitch = 0, depthPitch = 0, format = 0, width = 0, height = 0;
};
std::mutex g_stagingLock;   // readbacks are a handful per frame
std::unordered_map<void*, StagingCopy> g_staging;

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
    uint32_t interests() const override { return hook::InterestReadbackAnswer | hook::InterestReadbackSeen; }

    bool onGetData(ID3D11DeviceContext*, void* async, void* data, uint32_t size, int* hr) override {
        if (!detail::enabled()) return false;
        hook::QueryRecord* q = hook::registry().queries.find(async);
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
        const hook::ResourceRecord* rec = hook::registry().resources.find(object);
        if (!rec || rec->kind != 1 || rec->usage != D3D11_USAGE_STAGING || !rec->height || rec->width * rec->height > kMaxStagingPixels) return;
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
    std::call_once(g_answersOnce, [] { hook::addListener(&g_answers); });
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

Stats stats() {
    Stats s;
    s.drawsSkipped = g_skipped.load(std::memory_order_relaxed);
    s.queriesAnswered = g_queriesAnswered.load(std::memory_order_relaxed);
    s.mapsAnswered = g_mapsAnswered.load(std::memory_order_relaxed);
    s.stagingLearned = g_stagingLearned.load(std::memory_order_relaxed);
    return s;
}

namespace detail {
bool skipDraw(hook::ContextState& s, const DrawRecord& d, PassKind role) {
    if (!shouldSkip(d, role)) return false;
    bool queryOpen = false;
    for (hook::QueryRecord* q : s.openQueries) queryOpen = queryOpen || q;
    if (queryOpen) {
        if (g_keepQueried.load(std::memory_order_relaxed)) return false;
        for (hook::QueryRecord* q : s.openQueries)
            if (q) q->tainted.store(true, std::memory_order_relaxed);
    }
    // Counted without a lock prefix: only an approximate total is needed, and this is the draw path.
    g_skipped.store(g_skipped.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    return true;
}
}  // namespace detail

}  // namespace rtg::cutover
