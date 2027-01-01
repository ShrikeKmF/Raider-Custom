// MinHook detours on the D3D11 / DXGI functions behind the vtable entries.
//
// Cost rules for everything in this file:
//  - a call from a context that is not Arma's, or made by our own code, goes straight to the original;
//  - state hooks do a lock-free lookup and a few stores, never allocate, never lock;
//  - draw hooks add one listener fan-out; per-call timing is off unless the probe asks for it.
// Locks exist only where deferred contexts need them: the per-buffer spin lock on constant-buffer
// contents (a deferred thread may read while the immediate thread uploads).
#include "hook/hooks.h"
#include "hook/context_state.h"
#include "hook/vtable_slots.h"
#include "safety/safety.h"
#include "capture/cb_pool.h"
#include "capture/recorder.h"
#include "core/log.h"
#include <MinHook.h>
#include <intrin.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <mutex>

namespace rtg::hook {
namespace {

// ---------------------------------------------------------------- globals

// One per thread that runs listener callbacks, so "is any callback running?" can be asked from outside
// without the callbacks paying for a locked instruction: only the owning thread writes 'busy'.
constexpr uint32_t kFlightSlots = 128;
struct FlightSlot {
    std::atomic<uint32_t> owner{0};        // thread id; 0 = free
    std::atomic<uint32_t> busy{0};         // listener callbacks running on the owner thread (they can nest)
    char pad[56] = {};                     // a cache line each: no two threads write the same line
};
FlightSlot g_flight[kFlightSlots];
std::atomic<uint32_t> g_flightShared{0};   // the same count for threads that found every slot taken
std::atomic<bool> g_listenersPaused{true}; // no listener callback may start (until install)
// Maps a listener answered (the real Map never ran) whose Unmap has not come yet. While this is not zero
// the hooks must stay in: without them Arma's Unmap would reach D3D11 for a texture that is not mapped.
std::atomic<int32_t> g_answeredMaps{0};

struct ThreadData {
    int depth = 0;                         // > 0: calls on this thread are ours and pass straight through
    ID3D11DeviceContext* lastContext = nullptr;
    ContextState* lastState = nullptr;
    FlightSlot* flight = nullptr;
    bool flightTried = false;
};
thread_local ThreadData t_thread;

// Gives the thread's slot back when the thread ends. Touched only when a slot is claimed, so the
// per-call path never runs a thread-local constructor check for it.
struct FlightSlotOwner {
    FlightSlot* slot = nullptr;
    ~FlightSlotOwner() {
        if (slot) slot->owner.store(0, std::memory_order_release);
    }
};

void claimFlightSlot(ThreadData& t) noexcept {
    static thread_local FlightSlotOwner owner;
    t.flightTried = true;
    const uint32_t id = GetCurrentThreadId();
    for (uint32_t i = 0; i < kFlightSlots; ++i) {
        FlightSlot& slot = g_flight[(id / 4 + i) % kFlightSlots];
        uint32_t expected = 0;
        if (slot.owner.compare_exchange_strong(expected, id)) {
            owner.slot = &slot;
            t.flight = &slot;
            return;
        }
    }
}

// False: listeners are paused, nothing may be called. True must be paired with flightLeave.
inline bool flightEnter(ThreadData& t) noexcept {
    if (!t.flight && !t.flightTried) claimFlightSlot(t);
    if (t.flight) {
        // A plain store: pauseListeners() makes it visible with FlushProcessWriteBuffers before it reads.
        t.flight->busy.store(t.flight->busy.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        std::atomic_signal_fence(std::memory_order_seq_cst);   // the compiler keeps the store before the load; the flush does the rest
        if (!g_listenersPaused.load(std::memory_order_relaxed)) return true;
        t.flight->busy.store(t.flight->busy.load(std::memory_order_relaxed) - 1, std::memory_order_relaxed);
        return false;
    }
    g_flightShared.fetch_add(1);
    if (!g_listenersPaused.load()) return true;
    g_flightShared.fetch_sub(1);
    return false;
}

inline void flightLeave(ThreadData& t) noexcept {
    if (t.flight) t.flight->busy.store(t.flight->busy.load(std::memory_order_relaxed) - 1, std::memory_order_release);
    else g_flightShared.fetch_sub(1);
}

std::atomic<bool> g_live{false};           // hooks act (installed, and safety has not tripped)
std::atomic<bool> g_installed{false};
std::atomic<bool> g_recording{true};
std::atomic<bool> g_keepCb{true};          // constant-buffer contents are kept at upload, until the recorder says which frames need them
std::atomic<int32_t> g_substituted{0};     // DISCARD maps where Arma was handed our memory and Unmap has not carried it forward yet
std::atomic<bool> g_noSubstitute{false};   // the hooks are about to come out: no new ones
int32_t g_stuckMaps = 0;                   // under g_installLock: such maps that outlasted an earlier removal's wait, not waited for again
constexpr int64_t kInstanceBytesPerFrame = 4 * 1024 * 1024;
std::atomic<int64_t> g_instanceBudget{kInstanceBytesPerFrame};   // reset each frame; in practice only Arma's render thread takes from it
inline bool takeInstanceBudget(uint32_t bytes) {
    const int64_t left = g_instanceBudget.load(std::memory_order_relaxed);
    if (left < static_cast<int64_t>(bytes)) return false;
    g_instanceBudget.store(left - static_cast<int64_t>(bytes), std::memory_order_relaxed);
    return true;
}
std::atomic<bool> g_deferredDraws{false};  // a deferred context has drawn: other threads may read a constant buffer while it is mapped
std::atomic<bool> g_creationLive{false};   // between missions: only the device's Create* hooks are in, and they only record
std::atomic<bool> g_patched{false};        // some hook of ours is physically in Arma's functions (in use or not)
std::vector<void*> g_usageTargets;         // hooked functions other than the device's Create* (context, swap chain)
std::atomic<bool> g_timing{false};
std::atomic<ID3D11Device*> g_device{nullptr};
std::atomic<IDXGISwapChain*> g_swapChain{nullptr};
std::atomic<uint32_t> g_epoch{1};          // goes up each time the hooks go in; see refreshContext
std::mutex g_installLock;
bool g_minHookReady = false;

PtrMap<ContextState>& contexts() {
    static PtrMap<ContextState>* map = new PtrMap<ContextState>(64);   // never destroyed, as the registry
    return *map;
}

constexpr uint32_t kMaxListeners = 16;
struct ListenerSet {
    Listener* listener[kMaxListeners] = {};
    uint32_t interests[kMaxListeners] = {};
    uint32_t count = 0;
    uint32_t anyInterest = 0;
};
// Replaced whole on every change; old sets stay allocated because a hook may still be walking one.
std::atomic<const ListenerSet*> g_listeners{new ListenerSet()};
std::mutex g_listenerLock;

void hookFailure(const char* where) noexcept {
    safety::trip(safety::OffReason::Crashed, where);
}

template <class F>
inline void fanOut(uint32_t interest, F&& call) noexcept {
    const ListenerSet* set = g_listeners.load(std::memory_order_acquire);
    if (!(set->anyInterest & interest)) return;
    ThreadData& t = t_thread;
    if (!flightEnter(t)) return;
    ++t.depth;
    try {
        for (uint32_t i = 0; i < set->count; ++i)
            if (set->interests[i] & interest) call(*set->listener[i]);
    } catch (...) {
        hookFailure("a listener threw");
    }
    --t.depth;
    flightLeave(t);
}

// The processor's own counter, not QueryPerformanceCounter: on a PC where Windows uses the platform timer
// one QPC read takes about a microsecond, and four of them per call then swamp what is being measured
// (the first real run showed 4.3 microseconds per call whatever the call was). The recorder converts
// these ticks to milliseconds against QPC once per frame.
inline int64_t tscNow() { return static_cast<int64_t>(__rdtsc()); }

// Times one hooked call when the probe has timing on: whole detour, and the original inside it.
struct CallScope {
    ContextCounters* counters;
    int group;
    int64_t start = 0, originalStart = 0, original = 0;
    explicit CallScope(ContextState* state, int callGroup = CallOther) : counters(state ? &state->counters : nullptr), group(callGroup) {
        if (counters && g_timing.load(std::memory_order_relaxed)) start = tscNow();
    }
    CallScope(ContextCounters* into, int callGroup) : counters(into), group(callGroup), start(tscNow()) {}   // timing's own cost, see timingSelfTicks
    void in() { if (start) originalStart = tscNow(); }
    // A thread moved between processors whose counters differ can see time run backwards: such a span counts as nothing.
    void out() { if (start) { const int64_t d = tscNow() - originalStart; if (d > 0) original += d; } }
    ~CallScope() {
        if (!start) return;
        int64_t total = tscNow() - start;
        if (total < original) total = original;
        ContextCounters::add(counters->ticksTotal, total);
        ContextCounters::add(counters->ticksOriginal, original);
        ContextCounters::add(counters->calls, 1);
        ContextCounters::add(counters->groupTicks[group], total - original);
        ContextCounters::add(counters->groupCalls[group], 1);
    }
};

std::atomic<int64_t> g_timingSelfTicks{-1};
std::atomic<int64_t> g_presentTicks{0};

// ---------------------------------------------------------------- state tracking helpers

inline void trackShader(ContextState& s, int stage, void* shader) {
    const ShaderRecord* rec = liveShader(shader);
    s.bound.shaderObject[stage] = shader;
    s.bound.shader[stage] = rec;
    ShaderKey key = rec ? rec->key : 0;
    ShaderBinding& b = s.bound.proto.shaders;
    switch (stage) {
        case 0: b.vs = key; break;
        case 1: b.ps = key; break;
        case 2: b.gs = key; break;
        case 3: b.hs = key; break;
        default: b.ds = key; break;
    }
}

inline void trackConstantBuffers(ContextState& s, int stage, UINT start, UINT count, ID3D11Buffer* const* buffers) {
    if (!buffers) return;
    for (UINT i = 0; i < count && start + i < kCbSlots; ++i)
        s.bound.cb[stage][start + i] = resourceRecord(buffers[i]);
}

inline void trackShaderResources(ContextState& s, int stage, UINT start, UINT count, ID3D11ShaderResourceView* const* views) {
    if (!views) return;
    for (UINT i = 0; i < count && start + i < kSrvSlots; ++i) {
        const ViewRecord* v = viewRecord(views[i]);
        uint64_t id = v ? reinterpret_cast<uint64_t>(v->resource) : 0;
        if (stage == 1) {
            s.bound.proto.srv[start + i] = id;
            s.bound.proto.srvKey[start + i] = v && v->rec ? v->rec->contentKey.load(std::memory_order_relaxed) : 0;
        } else if (stage == 0) {
            s.bound.vsSrv[start + i] = id;
        } else {
            s.bound.gsSrv[start + i] = id;
        }
    }
}

inline void trackVertexBuffers(ContextState& s, UINT start, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets) {
    if (!buffers) return;
    for (UINT i = 0; i < count && start + i < 4; ++i) {
        const ResourceRecord* rec = resourceRecord(buffers[i]);
        BufferRange& r = s.bound.proto.vb[start + i];
        r.resourceId = reinterpret_cast<uint64_t>(buffers[i]);
        r.contentKey = rec ? rec->contentKey.load(std::memory_order_relaxed) : 0;
        r.size = rec ? rec->width : 0;
        r.stride = strides ? strides[i] : 0;
        r.offset = offsets ? offsets[i] : 0;
    }
}

inline void trackIndexBuffer(ContextState& s, ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) {
    const ResourceRecord* rec = resourceRecord(buffer);
    BufferRange& r = s.bound.proto.ib;
    r.resourceId = reinterpret_cast<uint64_t>(buffer);
    r.contentKey = rec ? rec->contentKey.load(std::memory_order_relaxed) : 0;
    r.size = rec ? rec->width : 0;
    r.stride = format == DXGI_FORMAT_R16_UINT ? 2u : 4u;
    r.offset = offset;
    s.bound.proto.indexFormat = static_cast<uint32_t>(format);
}

inline void trackTargets(ContextState& s, UINT count, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv) {
    BoundState& b = s.bound;
    const ResourceRecord* sizeFrom = nullptr;
    b.colorFormat = 0;
    for (UINT i = 0; i < 4; ++i) {
        const ViewRecord* v = (rtvs && i < count) ? viewRecord(rtvs[i]) : nullptr;
        b.colorTargets[i] = v ? reinterpret_cast<uint64_t>(v->resource) : 0;
        if (v && v->rec && !sizeFrom) {
            sizeFrom = v->rec;
            b.colorFormat = v->rec->format;
        }
    }
    const ViewRecord* d = viewRecord(dsv);
    if (d && d->rec) {
        // Kept for cut-over: a depth texture that has only ever been bound alone is a shadow map or the like.
        if (!d->rec->depthSince.load(std::memory_order_relaxed)) d->rec->depthSince.store(capture::currentFrame(), std::memory_order_relaxed);
        if (b.colorTargets[0] && !d->rec->depthWithColor.load(std::memory_order_relaxed)) d->rec->depthWithColor.store(true, std::memory_order_relaxed);
    }
    b.depthTarget = d ? reinterpret_cast<uint64_t>(d->resource) : 0;
    b.depthFormat = d && d->rec ? d->rec->format : 0;
    b.targetIsBackBuffer = sizeFrom && sizeFrom->backBuffer;
    if (!sizeFrom && d) sizeFrom = d->rec;
    b.targetWidth = sizeFrom ? sizeFrom->width : 0;
    b.targetHeight = sizeFrom ? sizeFrom->height : 0;
    b.targetSamples = sizeFrom ? sizeFrom->samples : 1;
}

inline void resetBound(ContextState& s) {
    s.bound = BoundState();
    s.bound.deferred = s.deferred;
}

template <class T>
inline void releaseAll(T** objects, UINT count) {
    for (UINT i = 0; i < count; ++i)
        if (objects[i]) objects[i]->Release();
}

// Reads what is bound right now. Needed once, for the immediate context: an engine that filters
// redundant state changes will never set again what it set before the hooks went in.
void syncFromContext(ContextState& s, ID3D11DeviceContext* c) {
    resetBound(s);
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr; ID3D11DomainShader* ds = nullptr;
    c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->GSGetShader(&gs, nullptr, nullptr);
    c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&ds, nullptr, nullptr);
    trackShader(s, 0, vs); trackShader(s, 1, ps); trackShader(s, 2, gs); trackShader(s, 3, hs); trackShader(s, 4, ds);
    if (vs) vs->Release();
    if (ps) ps->Release();
    if (gs) gs->Release();
    if (hs) hs->Release();
    if (ds) ds->Release();

    ID3D11Buffer* cbs[kCbSlots];
    c->VSGetConstantBuffers(0, kCbSlots, cbs); trackConstantBuffers(s, 0, 0, kCbSlots, cbs); releaseAll(cbs, kCbSlots);
    c->PSGetConstantBuffers(0, kCbSlots, cbs); trackConstantBuffers(s, 1, 0, kCbSlots, cbs); releaseAll(cbs, kCbSlots);
    c->GSGetConstantBuffers(0, kCbSlots, cbs); trackConstantBuffers(s, 2, 0, kCbSlots, cbs); releaseAll(cbs, kCbSlots);

    ID3D11ShaderResourceView* srvs[kSrvSlots];
    c->VSGetShaderResources(0, kSrvSlots, srvs); trackShaderResources(s, 0, 0, kSrvSlots, srvs); releaseAll(srvs, kSrvSlots);
    c->PSGetShaderResources(0, kSrvSlots, srvs); trackShaderResources(s, 1, 0, kSrvSlots, srvs); releaseAll(srvs, kSrvSlots);
    c->GSGetShaderResources(0, kSrvSlots, srvs); trackShaderResources(s, 2, 0, kSrvSlots, srvs); releaseAll(srvs, kSrvSlots);

    ID3D11Buffer* vbs[4]; UINT strides[4], offsets[4];
    c->IAGetVertexBuffers(0, 4, vbs, strides, offsets); trackVertexBuffers(s, 0, 4, vbs, strides, offsets); releaseAll(vbs, 4);
    ID3D11Buffer* ib = nullptr; DXGI_FORMAT ibFormat = DXGI_FORMAT_UNKNOWN; UINT ibOffset = 0;
    c->IAGetIndexBuffer(&ib, &ibFormat, &ibOffset); trackIndexBuffer(s, ib, ibFormat, ibOffset);
    if (ib) ib->Release();
    ID3D11InputLayout* layout = nullptr;
    c->IAGetInputLayout(&layout);
    s.bound.proto.inputLayoutId = idOf(registry().layouts, layout);
    if (layout) layout->Release();
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    c->IAGetPrimitiveTopology(&topology);
    s.bound.proto.topology = static_cast<uint8_t>(topology);

    ID3D11RenderTargetView* rtvs[4]; ID3D11DepthStencilView* dsv = nullptr;
    c->OMGetRenderTargets(4, rtvs, &dsv); trackTargets(s, 4, rtvs, dsv); releaseAll(rtvs, 4);
    if (dsv) dsv->Release();
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]; UINT vpCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetViewports(&vpCount, vp);
    if (vpCount > 0) { s.bound.viewport[0] = vp[0].TopLeftX; s.bound.viewport[1] = vp[0].TopLeftY; s.bound.viewport[2] = vp[0].Width; s.bound.viewport[3] = vp[0].Height; }
    // State objects made before the hooks have no id (0); their ids appear as Arma creates new ones.
}

// ---------------------------------------------------------------- context lookup

ContextState* lookupContext(ID3D11DeviceContext* c, ThreadData& t) {
    ID3D11Device* device = g_device.load(std::memory_order_acquire);
    if (!device) return nullptr;   // Arma's device is not known until its first Present
    ContextState* s = contexts().find(c);
    if (!s) {
        try {
            bool existed = false;
            s = contexts().obtain(c, &existed);
            if (!existed) {
                ID3D11Device* owner = nullptr;
                c->GetDevice(&owner);
                if (owner) owner->Release();
                s->context = c;
                s->deferred = c->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED;
                s->bound.deferred = s->deferred;
                s->epoch = g_epoch.load(std::memory_order_relaxed);
                if (owner == device) {
                    if (!s->deferred) syncFromContext(*s, c);
                    s->ours.store(true, std::memory_order_release);
                }
            }
        } catch (...) {
            hookFailure("context lookup");
            return nullptr;
        }
    }
    t.lastContext = c;
    t.lastState = s;
    return s;
}

// The hooks were out for a while (shutdown, then init for the next mission): what this context had bound
// when they came out is not what it has bound now.
// The context's open maps are forgotten. keepSubstituted: those where Arma holds our memory stay until
// their Unmap. Otherwise (the context itself is gone) they are over, and no longer counted.
void forgetMaps(ContextState& s, bool keepSubstituted) noexcept {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s.mapCount; ++i) {
        ActiveMap& m = s.maps[i];
        if (m.real && keepSubstituted) {
            if (kept != i) s.maps[kept] = std::move(m);
            ++kept;
        } else if (m.real && (m.own || m.rec->endWrite())) {
            g_substituted.fetch_sub(1);
        }
    }
    for (uint32_t i = kept; i < s.mapCount; ++i) s.maps[i] = ActiveMap();
    s.mapCount = kept;
}

inline void removeMap(ContextState& s, uint32_t i) noexcept {
    const uint32_t last = --s.mapCount;
    if (i != last) s.maps[i] = std::move(s.maps[last]);
    s.maps[last] = ActiveMap();
}

void refreshContext(ContextState& s, ID3D11DeviceContext* c, ThreadData& t) noexcept {
    s.epoch = g_epoch.load(std::memory_order_relaxed);
    s.drawIndex = 0;
    // Maps where Arma holds our memory stay until their Unmap; everything else from before the gap goes.
    forgetMaps(s, true);
    for (QueryRecord*& q : s.openQueries) q = nullptr;
    ++t.depth;
    try {
        s.cbUploads.clear();
        s.capture.reset();
        if (s.deferred) resetBound(s);   // a list recorded across the gap is not recorded; the next one is
        else syncFromContext(s, c);
    } catch (...) {
        hookFailure("context refresh");
    }
    --t.depth;
}

// Null means: pass the call through untouched.
inline ContextState* enter(ID3D11DeviceContext* c) {
    if (!g_live.load(std::memory_order_relaxed)) return nullptr;
    ThreadData& t = t_thread;
    if (t.depth) return nullptr;
    ContextState* s = t.lastContext == c ? t.lastState : lookupContext(c, t);
    if (!s || !s->ours.load(std::memory_order_relaxed)) return nullptr;
    if (s->epoch != g_epoch.load(std::memory_order_relaxed)) refreshContext(*s, c, t);
    return s;
}

inline bool deviceTracked(ID3D11Device* d) {
    if ((!g_live.load(std::memory_order_relaxed) && !g_creationLive.load(std::memory_order_relaxed)) || t_thread.depth) return false;
    // Before Arma's device is known every device is tracked: resources made early still get content keys.
    ID3D11Device* arma = g_device.load(std::memory_order_relaxed);
    return !arma || arma == d;
}

// Statements that can allocate (first sight of an object, uploads on deferred contexts) run inside this.
#define RTG_GUARDED(statement) \
    do { try { statement; } catch (...) { hookFailure(__FUNCTION__); } } while (0)

// ---------------------------------------------------------------- draw path

inline bool drawBegin(ContextState* s, ID3D11DeviceContext* c) {
    ContextCounters::add(s->counters.draws, 1);
    if (s->deferred && !g_deferredDraws.load(std::memory_order_relaxed)) g_deferredDraws.store(true, std::memory_order_relaxed);
    bool keep = true;
    if (g_recording.load(std::memory_order_relaxed)) {
        const uint32_t index = s->drawIndex;
        fanOut(InterestDraw, [&](Listener& l) { keep = l.onDraw(c, index) && keep; });
    }
    return keep;
}

inline void drawEnd(ContextState* s, ID3D11DeviceContext* c) {
    const uint32_t index = s->drawIndex++;
    if (g_recording.load(std::memory_order_relaxed)) fanOut(InterestDrawDone, [&](Listener& l) { l.onDrawDone(c, index); });
}

// ---------------------------------------------------------------- originals

#define X(name) void* o_##name[2] = {};
RTG_CTX_METHODS(X)
RTG_DEV_METHODS(X)
#undef X
void* o_Present[2] = {};
void* o_Present1[2] = {};
void* o_ResizeBuffers[2] = {};

template <class Fn>
inline Fn original(void* p) { return reinterpret_cast<Fn>(p); }

// ---------------------------------------------------------------- context detours
// V = 0: the function behind the immediate context's vtable entry; V = 1: the deferred context's,
// where d3d11.dll uses a different function for it. Each has its own trampoline.

#define CTX_DETOUR(ret, name, ...) template <int V> ret STDMETHODCALLTYPE hk_##name(ID3D11DeviceContext* c, ##__VA_ARGS__)
#define CTX_ORIG(name, ...) original<decltype(&hk_##name<V>)>(o_##name[V])(c, ##__VA_ARGS__)

CTX_DETOUR(void, Draw, UINT vertexCount, UINT startVertex) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        DrawCall& d = s->bound.draw;
        d = DrawCall();
        d.vertexCount = vertexCount; d.startVertex = startVertex;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(Draw, vertexCount, startVertex); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawIndexed, UINT indexCount, UINT startIndex, INT baseVertex) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        DrawCall& d = s->bound.draw;
        d = DrawCall();
        d.indexed = true; d.indexCount = indexCount; d.startIndex = startIndex; d.baseVertex = baseVertex;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawIndexed, indexCount, startIndex, baseVertex); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawInstanced, UINT vertexCount, UINT instanceCount, UINT startVertex, UINT startInstance) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        DrawCall& d = s->bound.draw;
        d = DrawCall();
        d.vertexCount = vertexCount; d.instanceCount = instanceCount; d.startVertex = startVertex; d.startInstance = startInstance;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawInstanced, vertexCount, instanceCount, startVertex, startInstance); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawIndexedInstanced, UINT indexCount, UINT instanceCount, UINT startIndex, INT baseVertex, UINT startInstance) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        DrawCall& d = s->bound.draw;
        d = DrawCall();
        d.indexed = true; d.indexCount = indexCount; d.instanceCount = instanceCount; d.startIndex = startIndex;
        d.baseVertex = baseVertex; d.startInstance = startInstance;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawIndexedInstanced, indexCount, instanceCount, startIndex, baseVertex, startInstance); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawAuto) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        s->bound.draw = DrawCall();
        s->bound.draw.autoCount = true;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawAuto); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawIndexedInstancedIndirect, ID3D11Buffer* args, UINT offset) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        s->bound.draw = DrawCall();
        s->bound.draw.indexed = true; s->bound.draw.indirect = true;   // counts live on the GPU; not read back
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawIndexedInstancedIndirect, args, offset); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, DrawInstancedIndirect, ID3D11Buffer* args, UINT offset) {
    ContextState* s = enter(c);
    CallScope scope(s, CallDraw);
    bool keep = true;
    if (s) {
        s->bound.draw = DrawCall();
        s->bound.draw.indirect = true;
        keep = drawBegin(s, c);
    }
    if (keep) { scope.in(); CTX_ORIG(DrawInstancedIndirect, args, offset); scope.out(); }
    if (s) drawEnd(s, c);
}

CTX_DETOUR(void, Dispatch, UINT x, UINT y, UINT z) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) ContextCounters::add(s->counters.dispatches, 1);
    scope.in(); CTX_ORIG(Dispatch, x, y, z); scope.out();
}

CTX_DETOUR(void, DispatchIndirect, ID3D11Buffer* args, UINT offset) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) ContextCounters::add(s->counters.dispatches, 1);
    scope.in(); CTX_ORIG(DispatchIndirect, args, offset); scope.out();
}

// A write whose bytes are not kept: what is held for the buffer is old from now on. On a deferred
// context the write only happens when the list runs, so it is noted with the list (no contents) and
// the record is marked again then, in case a kept write comes in between.
inline void unkeptWrite(ContextState* s, ResourceRecord* rec) {
    if (!rec->missed.load(std::memory_order_relaxed)) rec->missed.store(true, std::memory_order_relaxed);
    if (s->deferred) s->cbUploads.emplace_back(rec, nullptr);
}

// A buffer upload seen whole, with the bytes readable at 'data': keep constant-buffer contents, tell listeners.
inline void bufferWritten(ContextState* s, ID3D11DeviceContext* c, ResourceRecord* rec, void* resource, const void* data) {
    ContextCounters::add(s->counters.writes, 1);
    if (!g_recording.load(std::memory_order_relaxed)) return;
    const bool instance = rec->instanceStream.load(std::memory_order_relaxed);
    if (rec->constantBuffer || instance) {
        if (!g_keepCb.load(std::memory_order_relaxed) || (instance && (s->deferred || !takeInstanceBudget(rec->width)))) {
            unkeptWrite(s, rec);
        } else if (!s->deferred) {
            rec->writeShadow(data, rec->width);
            ContextCounters::add(s->counters.cbBytes, rec->width);
        } else {
            // Recorded now, in effect when the list is executed: kept with the context until then.
            auto copy = capture::acquireCbVector(rec->width);
            memcpy(copy->data(), data, rec->width);
            s->cbUploads.emplace_back(rec, std::move(copy));
            ContextCounters::add(s->counters.cbBytes, rec->width);
        }
    }
    const size_t size = rec->width;
    fanOut(InterestBufferWrite, [&](Listener& l) { l.onBufferWrite(c, resource, data, size); });
}

// A write to an instance buffer that the hooks do not see the bytes of: what is held for it is old.
inline void instanceStreamOverwritten(const void* resource) {
    if (ResourceRecord* rec = liveResource(resource); rec && rec->instanceStream.load(std::memory_order_relaxed))
        rec->missed.store(true, std::memory_order_relaxed);
}

// A write that is only passed to listeners: nothing of it is kept (the driver's memory is not read here).
inline void bufferSeen(ContextState* s, ID3D11DeviceContext* c, ResourceRecord* rec, void* resource, const void* data) {
    ContextCounters::add(s->counters.writes, 1);
    if (!g_recording.load(std::memory_order_relaxed)) return;
    const size_t size = rec->width;
    fanOut(InterestBufferWrite, [&](Listener& l) { l.onBufferWrite(c, resource, data, size); });
}

// A write Map of a constant buffer whose contents are wanted. Reading back from the memory the driver
// hands out is the one thing never to do (it may be write-combined). So for a DISCARD map Arma is handed
// ordinary memory of ours to write into, and Unmap carries it forward into the driver's memory:
//   immediate context  the record's shadow (64-byte aligned, still holding the buffer's last contents)
//   deferred context   a pooled block of its own (two contexts may map one buffer at once), which then
//                      becomes the context's upload without another copy
// Every such map is counted in g_substituted until that has happened, whatever state the hooks are in
// by then. Other map types (NO_OVERWRITE, WRITE) are still read at Unmap.
inline void beginConstantBufferMap(ContextState* s, ActiveMap& m, ResourceRecord* rec, D3D11_MAP type, D3D11_MAPPED_SUBRESOURCE* mapped) {
    if (type != D3D11_MAP_WRITE_DISCARD) return;
    if (!rec->constantBuffer && !takeInstanceBudget(rec->width)) return;   // an instance buffer, and this frame's budget is spent
    // Counted first, flag read second; the remover sets the flag first and reads the count second, all in
    // one order (seq_cst). So either the remover sees this map and waits for it, or this sees the flag.
    g_substituted.fetch_add(1);
    uint8_t* memory = nullptr;
    if (!g_noSubstitute.load()) {
        try {
            if (s->deferred) {
                m.own = capture::acquireCbVector(rec->width);
                memory = m.own->data();
            } else {
                memory = rec->beginWrite(g_deferredDraws.load(std::memory_order_relaxed));
            }
        } catch (...) {
            memory = nullptr;   // no memory for it: Arma keeps the driver's, as if this had not been tried
        }
    }
    if (!memory) {
        m.own.reset();
        g_substituted.fetch_sub(1);
        return;
    }
    m.real = mapped->pData;
    m.data = memory;
    m.size = rec->width;
    mapped->pData = memory;
}

// The one step that must never be lost: what Arma wrote goes to the driver's memory.
// False: the buffer died while mapped, so there is no driver memory any more and the map was uncounted then.
inline bool forwardSubstituted(const ActiveMap& m) noexcept {
    if (!m.own && !m.rec->endWrite()) return false;
    memcpy(m.real, m.data, m.size);
    g_substituted.fetch_sub(1);
    return true;
}

// Unmap arriving while the hooks are passive (a safety trip between Map and Unmap) or after the
// context's bookkeeping was reset: the substituted map is still found and carried forward.
void forwardOrphan(ID3D11DeviceContext* c, ID3D11Resource* resource, UINT subresource) noexcept {
    ContextState* s = contexts().find(c);
    if (!s) return;
    for (uint32_t i = s->mapCount; i-- > 0;) {
        ActiveMap& m = s->maps[i];
        if (!m.real || m.resource != resource || m.subresource != subresource) continue;
        forwardSubstituted(m);
        removeMap(*s, i);
        return;
    }
}

inline void endConstantBufferMap(ContextState* s, ID3D11DeviceContext* c, ActiveMap& m, void* resource) {
    if (!forwardSubstituted(m)) return;
    ContextCounters::add(s->counters.writes, 1);
    ContextCounters::add(s->counters.cbBytes, m.size);
    const size_t size = m.size;
    const void* data = m.data;
    // Recorded now, in effect when the list is executed: kept with the context until then.
    if (m.own) s->cbUploads.emplace_back(m.rec, m.own);
    fanOut(InterestBufferWrite, [&](Listener& l) { l.onBufferWrite(c, resource, data, size); });
}

// An entry left for this subresource by a Map that never had its Unmap (the buffer died mapped and its
// address is in use again): it would otherwise sit in the list for good.
inline void dropStaleMap(ContextState* s, void* resource, UINT subresource) noexcept {
    for (uint32_t i = s->mapCount; i-- > 0;) {
        ActiveMap& m = s->maps[i];
        if (m.resource != resource || m.subresource != subresource || m.answered) continue;
        if (m.real && (m.own || m.rec->endWrite())) g_substituted.fetch_sub(1);
        removeMap(*s, i);
    }
}

CTX_DETOUR(HRESULT, Map, ID3D11Resource* resource, UINT subresource, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped) {
    ContextState* s = enter(c);
    CallScope scope(s, CallUpload);
    const bool reading = type == D3D11_MAP_READ || type == D3D11_MAP_READ_WRITE;
    // Only the first subresource is ever answered (that is all cut-over learns), and only while the
    // answered Map can be remembered until its Unmap.
    if (s && reading && mapped && subresource == 0 && s->mapCount < 16) {
        int answer = S_OK;
        bool answered = false;
        fanOut(InterestReadbackAnswer, [&](Listener& l) { answered = answered || l.onMapRead(c, resource, mapped, &answer); });
        if (answered) {
            if (SUCCEEDED(answer)) {
                ActiveMap& m = s->maps[s->mapCount++];
                m = ActiveMap();
                m.resource = resource; m.subresource = subresource; m.answered = true;
                g_answeredMaps.fetch_add(1, std::memory_order_relaxed);
            }
            return static_cast<HRESULT>(answer);
        }
    }
    scope.in();
    HRESULT hr = CTX_ORIG(Map, resource, subresource, type, flags, mapped);
    scope.out();
    if (s && SUCCEEDED(hr) && mapped) {
        if (reading) {
            fanOut(InterestReadbackSeen, [&](Listener& l) { l.onReadback(c, 1, resource, mapped, subresource); });
        } else if (subresource == 0 && g_recording.load(std::memory_order_relaxed)) {
            ResourceRecord* rec = liveResource(resource);
            if (rec && rec->kind == 0) {
                const bool listened = (g_listeners.load(std::memory_order_acquire)->anyInterest & InterestBufferWrite) != 0;
                const bool instance = rec->instanceStream.load(std::memory_order_relaxed);
                const bool keep = (rec->constantBuffer || (instance && !s->deferred)) && g_keepCb.load(std::memory_order_relaxed);
                if (s->mapCount) dropStaleMap(s, resource, subresource);
                if ((keep || listened) && s->mapCount < 16) {
                    // Only buffers someone will look at are remembered until Unmap.
                    ActiveMap& m = s->maps[s->mapCount++];
                    m = ActiveMap();
                    m.resource = resource; m.rec = rec; m.data = mapped->pData;
                    if (keep) beginConstantBufferMap(s, m, rec, type, mapped);
                    // An instance buffer written where we cannot see (not a DISCARD map): what is held is old.
                    if (instance && !m.real) RTG_GUARDED(unkeptWrite(s, rec));
                } else if (rec->constantBuffer || instance) {
                    // Not kept: counted, and what is held for this buffer is marked old.
                    ContextCounters::add(s->counters.writes, 1);
                    RTG_GUARDED(unkeptWrite(s, rec));
                }
            }
        }
    }
    return hr;
}

CTX_DETOUR(void, Unmap, ID3D11Resource* resource, UINT subresource) {
    ContextState* s = enter(c);
    CallScope scope(s, CallUpload);
    if (!s && g_substituted.load(std::memory_order_relaxed) > 0) forwardOrphan(c, resource, subresource);
    if (s && s->mapCount) {
        for (uint32_t i = s->mapCount; i-- > 0;) {
            ActiveMap& m = s->maps[i];
            if (m.resource != resource || m.subresource != subresource) continue;
            ActiveMap found = std::move(m);
            removeMap(*s, i);
            if (found.answered) {   // the original Map never happened
                g_answeredMaps.fetch_sub(1, std::memory_order_relaxed);
                return;
            }
            // Before the original Unmap: the driver's pointer is gone after it.
            if (found.real) RTG_GUARDED(endConstantBufferMap(s, c, found, resource));
            else if (found.rec && found.data && found.rec->constantBuffer) RTG_GUARDED(bufferWritten(s, c, found.rec, resource, found.data));
            else if (found.rec && found.data) RTG_GUARDED(bufferSeen(s, c, found.rec, resource, found.data));
            break;
        }
    }
    scope.in(); CTX_ORIG(Unmap, resource, subresource); scope.out();
}

CTX_DETOUR(void, UpdateSubresource, ID3D11Resource* resource, UINT subresource, const D3D11_BOX* box, const void* data, UINT rowPitch, UINT depthPitch) {
    ContextState* s = enter(c);
    CallScope scope(s, CallUpload);
    if (s && data && subresource == 0 && !box) {
        if (ResourceRecord* rec = liveResource(resource)) {
            if (rec->kind == 0) {
                if (!rec->constantBuffer && rec->usage != D3D11_USAGE_DYNAMIC && g_recording.load(std::memory_order_relaxed)) {
                    // Filled once after creation: that fill is its content. Filled again: it is not immutable, no key.
                    const bool firstFill = rec->version++ == 0 && rec->contentKey.load(std::memory_order_relaxed) == 0;
                    rec->contentKey.store(firstFill ? (hash64(data, rec->width) | 1) : 0, std::memory_order_relaxed);
                }
                RTG_GUARDED(bufferWritten(s, c, rec, resource, data));
            } else if (rec->kind == 1 && g_recording.load(std::memory_order_relaxed) && rec->usage != D3D11_USAGE_DYNAMIC) {
                // As for buffers: the first fill of a texture made empty is its content; one that is filled
                // again changes over time and has no key (and is not hashed again on every update).
                const bool firstFill = rec->version++ == 0 && rec->contentKey.load(std::memory_order_relaxed) == 0;
                rec->contentKey.store(firstFill ? hashTextureLevel(rec->format, data, rowPitch, rec->width, rec->height) : 0, std::memory_order_relaxed);
            }
        }
    }
    if (s && box) instanceStreamOverwritten(resource);   // a partial update
    scope.in(); CTX_ORIG(UpdateSubresource, resource, subresource, box, data, rowPitch, depthPitch); scope.out();
}

#define SHADER_DETOUR(name, type, stage) \
    CTX_DETOUR(void, name, type* shader, ID3D11ClassInstance* const* instances, UINT instanceCount) { \
        ContextState* s = enter(c); \
        CallScope scope(s, CallSetShader); \
        if (s) trackShader(*s, stage, shader); \
        scope.in(); CTX_ORIG(name, shader, instances, instanceCount); scope.out(); \
    }
SHADER_DETOUR(VSSetShader, ID3D11VertexShader, 0)
SHADER_DETOUR(PSSetShader, ID3D11PixelShader, 1)
SHADER_DETOUR(GSSetShader, ID3D11GeometryShader, 2)
SHADER_DETOUR(HSSetShader, ID3D11HullShader, 3)
SHADER_DETOUR(DSSetShader, ID3D11DomainShader, 4)
#undef SHADER_DETOUR

#define CB_DETOUR(name, stage) \
    CTX_DETOUR(void, name, UINT start, UINT count, ID3D11Buffer* const* buffers) { \
        ContextState* s = enter(c); \
        CallScope scope(s, CallSetConstants); \
        if (s) RTG_GUARDED(trackConstantBuffers(*s, stage, start, count, buffers)); \
        scope.in(); CTX_ORIG(name, start, count, buffers); scope.out(); \
    }
CB_DETOUR(VSSetConstantBuffers, 0)
CB_DETOUR(PSSetConstantBuffers, 1)
CB_DETOUR(GSSetConstantBuffers, 2)
#undef CB_DETOUR

#define SRV_DETOUR(name, stage) \
    CTX_DETOUR(void, name, UINT start, UINT count, ID3D11ShaderResourceView* const* views) { \
        ContextState* s = enter(c); \
        CallScope scope(s, CallSetResources); \
        if (s) RTG_GUARDED(trackShaderResources(*s, stage, start, count, views)); \
        scope.in(); CTX_ORIG(name, start, count, views); scope.out(); \
    }
SRV_DETOUR(VSSetShaderResources, 0)
SRV_DETOUR(PSSetShaderResources, 1)
SRV_DETOUR(GSSetShaderResources, 2)
#undef SRV_DETOUR

CTX_DETOUR(void, IASetVertexBuffers, UINT start, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) RTG_GUARDED(trackVertexBuffers(*s, start, count, buffers, strides, offsets));
    scope.in(); CTX_ORIG(IASetVertexBuffers, start, count, buffers, strides, offsets); scope.out();
}

CTX_DETOUR(void, IASetIndexBuffer, ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) RTG_GUARDED(trackIndexBuffer(*s, buffer, format, offset));
    scope.in(); CTX_ORIG(IASetIndexBuffer, buffer, format, offset); scope.out();
}

CTX_DETOUR(void, IASetInputLayout, ID3D11InputLayout* layout) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) s->bound.proto.inputLayoutId = idOf(registry().layouts, layout);
    scope.in(); CTX_ORIG(IASetInputLayout, layout); scope.out();
}

CTX_DETOUR(void, IASetPrimitiveTopology, D3D11_PRIMITIVE_TOPOLOGY topology) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) s->bound.proto.topology = static_cast<uint8_t>(topology);
    scope.in(); CTX_ORIG(IASetPrimitiveTopology, topology); scope.out();
}

inline void targetsChanged(ContextState* s, ID3D11DeviceContext* c) {
    (void)s;
    fanOut(InterestTargets, [&](Listener& l) { l.onTargetsChanged(c); });
}

CTX_DETOUR(void, OMSetRenderTargets, UINT count, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) {
        RTG_GUARDED(trackTargets(*s, count, rtvs, dsv));
        targetsChanged(s, c);
    }
    scope.in(); CTX_ORIG(OMSetRenderTargets, count, rtvs, dsv); scope.out();
}

CTX_DETOUR(void, OMSetRenderTargetsAndUnorderedAccessViews, UINT count, ID3D11RenderTargetView* const* rtvs, ID3D11DepthStencilView* dsv,
           UINT uavStart, UINT uavCount, ID3D11UnorderedAccessView* const* uavs, const UINT* initialCounts) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s && count != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) {
        RTG_GUARDED(trackTargets(*s, count, rtvs, dsv));
        targetsChanged(s, c);
    }
    scope.in(); CTX_ORIG(OMSetRenderTargetsAndUnorderedAccessViews, count, rtvs, dsv, uavStart, uavCount, uavs, initialCounts); scope.out();
}

CTX_DETOUR(void, OMSetBlendState, ID3D11BlendState* state, const FLOAT* factor, UINT sampleMask) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) s->bound.proto.blendId = idOf(registry().states, state);
    scope.in(); CTX_ORIG(OMSetBlendState, state, factor, sampleMask); scope.out();
}

CTX_DETOUR(void, OMSetDepthStencilState, ID3D11DepthStencilState* state, UINT stencilRef) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) s->bound.proto.depthId = idOf(registry().states, state);
    scope.in(); CTX_ORIG(OMSetDepthStencilState, state, stencilRef); scope.out();
}

CTX_DETOUR(void, RSSetState, ID3D11RasterizerState* state) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s) s->bound.proto.rasterId = idOf(registry().states, state);
    scope.in(); CTX_ORIG(RSSetState, state); scope.out();
}

CTX_DETOUR(void, RSSetViewports, UINT count, const D3D11_VIEWPORT* viewports) {
    ContextState* s = enter(c);
    CallScope scope(s, CallSetState);
    if (s && count && viewports) {
        float* v = s->bound.viewport;
        v[0] = viewports[0].TopLeftX; v[1] = viewports[0].TopLeftY; v[2] = viewports[0].Width; v[3] = viewports[0].Height;
    }
    scope.in(); CTX_ORIG(RSSetViewports, count, viewports); scope.out();
}

CTX_DETOUR(void, ClearRenderTargetView, ID3D11RenderTargetView* view, const FLOAT* colour) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) ContextCounters::add(s->counters.clears, 1);
    scope.in(); CTX_ORIG(ClearRenderTargetView, view, colour); scope.out();
}

CTX_DETOUR(void, ClearDepthStencilView, ID3D11DepthStencilView* view, UINT flags, FLOAT depth, UINT8 stencil) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) ContextCounters::add(s->counters.clears, 1);
    scope.in(); CTX_ORIG(ClearDepthStencilView, view, flags, depth, stencil); scope.out();
}

inline bool isOcclusion(const QueryRecord* q) {
    return q && (q->type == D3D11_QUERY_OCCLUSION || q->type == D3D11_QUERY_OCCLUSION_PREDICATE);
}

CTX_DETOUR(void, Begin, ID3D11Asynchronous* async) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        QueryRecord* q = liveQuery(async);
        if (isOcclusion(q)) {
            q->tainted.store(false, std::memory_order_relaxed);
            for (QueryRecord*& open : s->openQueries)
                if (!open) { open = q; break; }
        }
        fanOut(InterestQueryScope, [&](Listener& l) { l.onQueryScope(c, async, true); });
    }
    scope.in(); CTX_ORIG(Begin, async); scope.out();
}

CTX_DETOUR(void, End, ID3D11Asynchronous* async) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        QueryRecord* q = liveQuery(async);
        if (isOcclusion(q))
            for (QueryRecord*& open : s->openQueries)
                if (open == q) { open = nullptr; break; }
        fanOut(InterestQueryScope, [&](Listener& l) { l.onQueryScope(c, async, false); });
    }
    scope.in(); CTX_ORIG(End, async); scope.out();
}

CTX_DETOUR(HRESULT, GetData, ID3D11Asynchronous* async, void* data, UINT size, UINT flags) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        int answer = S_OK;
        bool answered = false;
        fanOut(InterestReadbackAnswer, [&](Listener& l) { answered = answered || l.onGetData(c, async, data, size, &answer); });
        if (answered) return static_cast<HRESULT>(answer);
    }
    scope.in();
    HRESULT hr = CTX_ORIG(GetData, async, data, size, flags);
    scope.out();
    if (s && hr == S_OK && data && size) {
        QueryRecord* q = liveQuery(async);
        if (q && q->type == D3D11_QUERY_OCCLUSION && size >= sizeof(UINT64) && !q->tainted.load(std::memory_order_relaxed))
            q->lastGood.store(*static_cast<const UINT64*>(data), std::memory_order_relaxed);
        fanOut(InterestReadbackSeen, [&](Listener& l) { l.onReadback(c, 0, async, data, size); });
    }
    return hr;
}

CTX_DETOUR(void, CopyResource, ID3D11Resource* dst, ID3D11Resource* src) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        instanceStreamOverwritten(dst);
        fanOut(InterestCopy, [&](Listener& l) { l.onCopy(c, dst, src); });
    }
    scope.in(); CTX_ORIG(CopyResource, dst, src); scope.out();
}

CTX_DETOUR(void, CopySubresourceRegion, ID3D11Resource* dst, UINT dstSub, UINT x, UINT y, UINT z, ID3D11Resource* src, UINT srcSub, const D3D11_BOX* box) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        instanceStreamOverwritten(dst);
        fanOut(InterestCopy, [&](Listener& l) { l.onCopy(c, dst, src); });
    }
    scope.in(); CTX_ORIG(CopySubresourceRegion, dst, dstSub, x, y, z, src, srcSub, box); scope.out();
}

CTX_DETOUR(void, ResolveSubresource, ID3D11Resource* dst, UINT dstSub, ID3D11Resource* src, UINT srcSub, DXGI_FORMAT format) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) fanOut(InterestCopy, [&](Listener& l) { l.onCopy(c, dst, src); });
    scope.in(); CTX_ORIG(ResolveSubresource, dst, dstSub, src, srcSub, format); scope.out();
}

CTX_DETOUR(void, ExecuteCommandList, ID3D11CommandList* list, BOOL restoreState) {
    ContextState* s = enter(c);
    CallScope scope(s);
    // The recorder merges the list's draws here, in submission order, before the list runs.
    if (s) fanOut(InterestCommandLists, [&](Listener& l) { l.onExecuteCommandList(c, list); });
    scope.in(); CTX_ORIG(ExecuteCommandList, list, restoreState); scope.out();
    if (s && !restoreState) {
        resetBound(*s);   // D3D11 leaves the context in its default state
        targetsChanged(s, c);
    }
}

CTX_DETOUR(HRESULT, FinishCommandList, BOOL restoreState, ID3D11CommandList** list) {
    ContextState* s = enter(c);
    CallScope scope(s);
    scope.in();
    HRESULT hr = CTX_ORIG(FinishCommandList, restoreState, list);
    scope.out();
    if (s) {
        if (SUCCEEDED(hr) && list && *list) {
            void* made = *list;
            fanOut(InterestCommandLists, [&](Listener& l) { l.onFinishCommandList(c, made); });
        }
        s->cbUploads.clear();   // the recorder has taken what it wanted
        s->drawIndex = 0;
        forgetMaps(*s, false);   // a map still open here is over
        if (!restoreState) {
            resetBound(*s);
            targetsChanged(s, c);
        }
    }
    return hr;
}

CTX_DETOUR(void, ClearState) {
    ContextState* s = enter(c);
    CallScope scope(s);
    if (s) {
        resetBound(*s);
        targetsChanged(s, c);
    }
    scope.in(); CTX_ORIG(ClearState); scope.out();
}

#undef CTX_DETOUR
#undef CTX_ORIG

// ---------------------------------------------------------------- device detours

#define DEV_ORIG(name) original<decltype(&hk_##name)>(o_##name[0])

HRESULT STDMETHODCALLTYPE hk_CreateBuffer(ID3D11Device* d, const D3D11_BUFFER_DESC* desc, const D3D11_SUBRESOURCE_DATA* init, ID3D11Buffer** out) {
    HRESULT hr = DEV_ORIG(CreateBuffer)(d, desc, init, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) {
        RTG_GUARDED(registerBuffer(*out, desc, init));
        fanOut(InterestResourceCreated, [&](Listener& l) { l.onResourceCreated(*out, 0, desc, init); });
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateTexture2D(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* init, ID3D11Texture2D** out) {
    HRESULT hr = DEV_ORIG(CreateTexture2D)(d, desc, init, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) {
        RTG_GUARDED(registerTexture2D(*out, desc, init));
        fanOut(InterestResourceCreated, [&](Listener& l) { l.onResourceCreated(*out, 1, desc, init); });
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateTexture3D(ID3D11Device* d, const D3D11_TEXTURE3D_DESC* desc, const D3D11_SUBRESOURCE_DATA* init, ID3D11Texture3D** out) {
    HRESULT hr = DEV_ORIG(CreateTexture3D)(d, desc, init, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) {
        RTG_GUARDED(registerTexture3D(*out, desc, init));
        fanOut(InterestResourceCreated, [&](Listener& l) { l.onResourceCreated(*out, 2, desc, init); });
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateShaderResourceView(ID3D11Device* d, ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, ID3D11ShaderResourceView** out) {
    HRESULT hr = DEV_ORIG(CreateShaderResourceView)(d, resource, desc, out);
    if (SUCCEEDED(hr) && out && *out && deviceTracked(d)) RTG_GUARDED(registerView(*out, resource));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateRenderTargetView(ID3D11Device* d, ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** out) {
    HRESULT hr = DEV_ORIG(CreateRenderTargetView)(d, resource, desc, out);
    if (SUCCEEDED(hr) && out && *out && deviceTracked(d)) RTG_GUARDED(registerView(*out, resource));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateDepthStencilView(ID3D11Device* d, ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* desc, ID3D11DepthStencilView** out) {
    HRESULT hr = DEV_ORIG(CreateDepthStencilView)(d, resource, desc, out);
    if (SUCCEEDED(hr) && out && *out && deviceTracked(d)) RTG_GUARDED(registerView(*out, resource));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateInputLayout(ID3D11Device* d, const D3D11_INPUT_ELEMENT_DESC* elements, UINT count, const void* bytecode, SIZE_T size, ID3D11InputLayout** out) {
    HRESULT hr = DEV_ORIG(CreateInputLayout)(d, elements, count, bytecode, size, out);
    if (SUCCEEDED(hr) && out && *out && elements && deviceTracked(d)) RTG_GUARDED(registerLayout(*out, elements, count));
    return hr;
}

inline void shaderCreated(ID3D11Device* d, const void* bytecode, SIZE_T size, int stage, void* shader) {
    if (!bytecode || !size || !deviceTracked(d)) return;
    RTG_GUARDED(registerShader(shader, bytecode, size, stage));
    fanOut(InterestShaderCreated, [&](Listener& l) { l.onShaderCreated(bytecode, size, stage, shader); });
}

#define SHADER_CREATE(name, type, stage) \
    HRESULT STDMETHODCALLTYPE hk_##name(ID3D11Device* d, const void* bytecode, SIZE_T size, ID3D11ClassLinkage* linkage, type** out) { \
        HRESULT hr = DEV_ORIG(name)(d, bytecode, size, linkage, out); \
        if (SUCCEEDED(hr) && out && *out) shaderCreated(d, bytecode, size, stage, *out); \
        return hr; \
    }
SHADER_CREATE(CreateVertexShader, ID3D11VertexShader, 0)
SHADER_CREATE(CreatePixelShader, ID3D11PixelShader, 1)
SHADER_CREATE(CreateGeometryShader, ID3D11GeometryShader, 2)
SHADER_CREATE(CreateHullShader, ID3D11HullShader, 3)
SHADER_CREATE(CreateDomainShader, ID3D11DomainShader, 4)
#undef SHADER_CREATE

HRESULT STDMETHODCALLTYPE hk_CreateBlendState(ID3D11Device* d, const D3D11_BLEND_DESC* desc, ID3D11BlendState** out) {
    HRESULT hr = DEV_ORIG(CreateBlendState)(d, desc, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) RTG_GUARDED(registerState(*out, 0, desc, sizeof(*desc)));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateDepthStencilState(ID3D11Device* d, const D3D11_DEPTH_STENCIL_DESC* desc, ID3D11DepthStencilState** out) {
    HRESULT hr = DEV_ORIG(CreateDepthStencilState)(d, desc, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) RTG_GUARDED(registerState(*out, 1, desc, sizeof(*desc)));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateRasterizerState(ID3D11Device* d, const D3D11_RASTERIZER_DESC* desc, ID3D11RasterizerState** out) {
    HRESULT hr = DEV_ORIG(CreateRasterizerState)(d, desc, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) RTG_GUARDED(registerState(*out, 2, desc, sizeof(*desc)));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateQuery(ID3D11Device* d, const D3D11_QUERY_DESC* desc, ID3D11Query** out) {
    HRESULT hr = DEV_ORIG(CreateQuery)(d, desc, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) RTG_GUARDED(registerQuery(*out, desc->Query, false));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreatePredicate(ID3D11Device* d, const D3D11_QUERY_DESC* desc, ID3D11Predicate** out) {
    HRESULT hr = DEV_ORIG(CreatePredicate)(d, desc, out);
    if (SUCCEEDED(hr) && out && *out && desc && deviceTracked(d)) RTG_GUARDED(registerQuery(*out, desc->Query, true));
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_CreateDeferredContext(ID3D11Device* d, UINT flags, ID3D11DeviceContext** out) {
    HRESULT hr = DEV_ORIG(CreateDeferredContext)(d, flags, out);
    // Not behind deviceTracked: a context of another device at a recycled address must lose 'ours'.
    if (SUCCEEDED(hr) && out && *out && g_live.load(std::memory_order_relaxed)) {
        try {
            ContextState* s = contexts().obtain(*out);
            s->ours.store(false, std::memory_order_release);
            s->context = *out;
            s->deferred = true;
            s->epoch = g_epoch.load(std::memory_order_relaxed);
            resetBound(*s);
            s->drawIndex = 0;
            forgetMaps(*s, false);   // left by a context that used to be at this address
            s->cbUploads.clear();
            for (QueryRecord*& q : s->openQueries) q = nullptr;
            s->capture.reset();
            ID3D11Device* arma = g_device.load(std::memory_order_acquire);
            // Before Arma's device is known this stays false; the first Present settles it (adoptDevice).
            if (arma && arma == d && !t_thread.depth) s->ours.store(true, std::memory_order_release);
        } catch (...) {
            hookFailure("CreateDeferredContext");
        }
    }
    return hr;
}

#undef DEV_ORIG

// ---------------------------------------------------------------- swap chain detours

void adoptDevice(IDXGISwapChain* sc) {
    ID3D11Device* device = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&device))) || !device) return;   // not a D3D11 swap chain
    // No reference is kept: Arma owns its device, and we must not change when it dies.
    device->Release();
    g_swapChain.store(sc, std::memory_order_release);
    g_device.store(device, std::memory_order_release);
    // Deferred contexts made before now were left unclaimed; claim those that belong to this device.
    contexts().forEach([&](const void* key, ContextState& s) {
        if (!s.deferred || s.ours.load(std::memory_order_relaxed)) return;
        ID3D11DeviceContext* ctx = static_cast<ID3D11DeviceContext*>(const_cast<void*>(key));
        ID3D11Device* owner = nullptr;
        ctx->GetDevice(&owner);
        if (owner) owner->Release();
        if (owner == device) s.ours.store(true, std::memory_order_release);
    });
    RTG_LOGI("hook", "Arma's D3D11 device found at first Present (feature level 0x%x)", static_cast<unsigned>(device->GetFeatureLevel()));
}

void noteBackBuffer(IDXGISwapChain* sc) {
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) && back) {
        RTG_GUARDED(markBackBuffer(back));
        back->Release();
    }
}

// False: not Arma's swap chain, or nothing to do.
bool presentBegin(IDXGISwapChain* sc, UINT flags) {
    if (!g_live.load(std::memory_order_relaxed) || t_thread.depth || (flags & DXGI_PRESENT_TEST)) return false;
    if (!g_device.load(std::memory_order_acquire)) {
        adoptDevice(sc);
        if (!g_device.load(std::memory_order_acquire)) return false;
        noteBackBuffer(sc);
    }
    if (g_swapChain.load(std::memory_order_relaxed) != sc) {
        // A new swap chain on the same device (Arma rebuilt it): follow it. Any other device's is not ours.
        ID3D11Device* device = nullptr;
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&device))) || !device) return false;
        device->Release();
        if (device != g_device.load(std::memory_order_relaxed)) return false;
        g_swapChain.store(sc, std::memory_order_release);
        noteBackBuffer(sc);
        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(sc->GetDesc(&desc)))
            fanOut(InterestPresent, [&](Listener& l) { l.onResize(sc, desc.BufferDesc.Width, desc.BufferDesc.Height); });
    }
    fanOut(InterestPresent, [&](Listener& l) { l.onPresentBegin(sc); });
    return true;
}

void presentEnd(IDXGISwapChain* sc) {
    fanOut(InterestPresent, [&](Listener& l) { l.onPresentEnd(sc); });
    // The immediate context's draw index is per frame.
    contexts().forEach([](const void*, ContextState& state) {
        if (!state.deferred) state.drawIndex = 0;
    });
}

HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* sc, UINT syncInterval, UINT flags) {
    const int64_t before = tscNow();
    const bool ours = presentBegin(sc, flags);
    if (ours) g_presentTicks.store(tscNow() - before, std::memory_order_relaxed);
    // Whatever DXGI does to the context inside Present (and a Present that forwards to Present1) is not Arma drawing.
    ++t_thread.depth;
    HRESULT hr = original<decltype(&hk_Present)>(o_Present[0])(sc, syncInterval, flags);
    --t_thread.depth;
    if (ours) presentEnd(sc);
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_Present1(IDXGISwapChain1* sc, UINT syncInterval, UINT flags, const DXGI_PRESENT_PARAMETERS* params) {
    const int64_t before = tscNow();
    const bool ours = presentBegin(sc, flags);
    if (ours) g_presentTicks.store(tscNow() - before, std::memory_order_relaxed);
    ++t_thread.depth;
    HRESULT hr = original<decltype(&hk_Present1)>(o_Present1[0])(sc, syncInterval, flags, params);
    --t_thread.depth;
    if (ours) presentEnd(sc);
    return hr;
}

HRESULT STDMETHODCALLTYPE hk_ResizeBuffers(IDXGISwapChain* sc, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags) {
    ++t_thread.depth;
    HRESULT hr = original<decltype(&hk_ResizeBuffers)>(o_ResizeBuffers[0])(sc, count, width, height, format, flags);
    --t_thread.depth;
    if (SUCCEEDED(hr) && g_live.load(std::memory_order_relaxed) && !t_thread.depth && g_swapChain.load(std::memory_order_relaxed) == sc) {
        noteBackBuffer(sc);
        DXGI_SWAP_CHAIN_DESC desc{};
        if (SUCCEEDED(sc->GetDesc(&desc))) {   // width or height 0 means "use the window's size"
            width = desc.BufferDesc.Width;
            height = desc.BufferDesc.Height;
        }
        fanOut(InterestPresent, [&](Listener& l) { l.onResize(sc, width, height); });
    }
    return hr;
}

// ---------------------------------------------------------------- install

enum class Family { Context, Device, SwapChain };
struct HookEntry {
    const char* name;
    Family family;
    unsigned slot;
    void* detour[2];
    void** original;     // two entries
    bool required;
};

#define CTX_ENTRY(name) {#name, Family::Context, slots::ctx_##name, {reinterpret_cast<void*>(&hk_##name<0>), reinterpret_cast<void*>(&hk_##name<1>)}, o_##name, true},
#define DEV_ENTRY(name) {#name, Family::Device, slots::dev_##name, {reinterpret_cast<void*>(&hk_##name), nullptr}, o_##name, true},

std::vector<HookEntry> hookEntries() {
    return {
        RTG_CTX_METHODS(CTX_ENTRY)
        RTG_DEV_METHODS(DEV_ENTRY)
        {"Present", Family::SwapChain, slots::sc_Present, {reinterpret_cast<void*>(&hk_Present), nullptr}, o_Present, true},
        {"ResizeBuffers", Family::SwapChain, slots::sc_ResizeBuffers, {reinterpret_cast<void*>(&hk_ResizeBuffers), nullptr}, o_ResizeBuffers, true},
    };
}
#undef CTX_ENTRY
#undef DEV_ENTRY

// True if 'target' also sits in a different slot of the vtable: one function serving two methods
// (a shared stub) cannot take a detour written for one of them.
bool sharedWithOtherSlot(void** vtable, unsigned count, unsigned slot, void* target) {
    for (unsigned i = 0; i < count; ++i)
        if (i != slot && vtable[i] == target) return true;
    return false;
}

LRESULT CALLBACK throwawayWndProc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(w, m, wp, lp); }

struct Throwaway {
    HWND window = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* immediate = nullptr;
    ID3D11DeviceContext* deferred = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    IDXGISwapChain1* swapChain1 = nullptr;

    bool create() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = throwawayWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"rtg_renderer_probe_window";
        RegisterClassExW(&wc);
        window = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPED, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);   // never shown
        if (!window) return false;
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferCount = 1;
        desc.BufferDesc.Width = 16;
        desc.BufferDesc.Height = 16;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.OutputWindow = window;
        desc.SampleDesc.Count = 1;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        // Hardware first: the same d3d11.dll code paths as the game's device. WARP only if that fails.
        for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &desc, &swapChain, &device, nullptr, &immediate);
            if (SUCCEEDED(hr)) break;
        }
        if (!device || !swapChain || !immediate) return false;
        device->CreateDeferredContext(0, &deferred);
        swapChain->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&swapChain1));
        return true;
    }
    ~Throwaway() {
        if (swapChain1) swapChain1->Release();
        if (swapChain) swapChain->Release();
        if (deferred) deferred->Release();
        if (immediate) immediate->Release();
        if (device) device->Release();
        if (window) DestroyWindow(window);
        UnregisterClassW(L"rtg_renderer_probe_window", GetModuleHandleW(nullptr));
    }
};

inline void** vtableOf(void* object) { return *reinterpret_cast<void***>(object); }

bool createHooks() {
    Throwaway t;
    if (!t.create()) {
        RTG_LOGE("hook", "could not create the throwaway D3D11 device and swap chain");
        return false;
    }
    void** immVt = vtableOf(t.immediate);
    void** defVt = t.deferred ? vtableOf(t.deferred) : nullptr;
    void** devVt = vtableOf(t.device);
    void** scVt = vtableOf(t.swapChain);
    // The object behind the pointer implements the newest interface; only the entries of the
    // interface we know it has are compared.
    ID3D11DeviceContext1* ctx1 = nullptr;
    t.immediate->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void**>(&ctx1));
    const unsigned ctxSlots = ctx1 ? slots::ctx1_count : slots::ctx_count;
    if (ctx1) ctx1->Release();

    unsigned separateDeferred = 0, sharedDeferred = 0;
    bool ok = true;
    for (const HookEntry& e : hookEntries()) {
        void** vt = e.family == Family::Context ? immVt : (e.family == Family::Device ? devVt : scVt);
        unsigned count = e.family == Family::Context ? ctxSlots : (e.family == Family::Device ? slots::dev_count : slots::sc_count);
        void* target = vt[e.slot];
        if (sharedWithOtherSlot(vt, count, e.slot, target)) {
            RTG_LOGE("hook", "%s shares its function with another method; cannot hook it safely", e.name);
            ok = false;
            continue;
        }
        MH_STATUS st = MH_CreateHook(target, e.detour[0], &e.original[0]);
        if (st != MH_OK) {
            RTG_LOGE("hook", "MH_CreateHook(%s) failed: %s", e.name, MH_StatusToString(st));
            ok = false;
            continue;
        }
        if (e.family != Family::Device) g_usageTargets.push_back(target);
        if (e.family != Family::Context || !defVt) continue;
        void* deferredTarget = defVt[e.slot];
        if (deferredTarget == target) {
            ++sharedDeferred;   // one function serves both kinds of context; the detour tells them apart by ContextState
            continue;
        }
        ++separateDeferred;
        if (sharedWithOtherSlot(defVt, count, e.slot, deferredTarget) || sharedWithOtherSlot(immVt, count, e.slot, deferredTarget)) {
            // Typically a stub for something deferred contexts do not support (GetData). Left alone.
            RTG_LOGW("hook", "deferred %s is a shared stub; not hooked", e.name);
            continue;
        }
        st = MH_CreateHook(deferredTarget, e.detour[1], &e.original[1]);
        if (st != MH_OK) {
            RTG_LOGE("hook", "MH_CreateHook(deferred %s) failed: %s", e.name, MH_StatusToString(st));
            ok = false;
        } else {
            g_usageTargets.push_back(deferredTarget);
        }
    }
    RTG_LOGI("hook", "context methods: %u use the same function for immediate and deferred contexts, %u have their own", sharedDeferred, separateDeferred);

    // Present1 is optional: Arma may never call it, and an old DXGI does not have it.
    if (t.swapChain1) {
        void** sc1Vt = vtableOf(t.swapChain1);
        void* target = sc1Vt[slots::sc_Present1];
        if (!sharedWithOtherSlot(sc1Vt, slots::sc1_count, slots::sc_Present1, target)) {
            MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&hk_Present1), &o_Present1[0]);
            if (st != MH_OK) RTG_LOGW("hook", "Present1 not hooked: %s", MH_StatusToString(st));
            else g_usageTargets.push_back(target);
        }
    }
    return ok;
}

}  // namespace

// ---------------------------------------------------------------- public

bool install() {
    std::lock_guard<std::mutex> guard(g_installLock);
    if (g_installed.load(std::memory_order_acquire)) return true;
    try {
        if (!g_minHookReady) {
            MH_STATUS st = MH_Initialize();
            if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
                RTG_LOGE("hook", "MH_Initialize failed: %s", MH_StatusToString(st));
                return false;
            }
            if (!createHooks()) {
                MH_Uninitialize();   // nothing was enabled yet, so nothing can be inside a trampoline
                return false;
            }
            g_minHookReady = true;
            // Our detours, trampolines and destroy notifiers are reachable from Arma's code from now on.
            // Pin the module so nothing can unload it under them; it goes when the process goes.
            HMODULE self = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCWSTR>(&install), &self);
        }
        MH_STATUS st = MH_EnableHook(MH_ALL_HOOKS);   // one pass with other threads suspended
        if (st != MH_OK) {
            RTG_LOGE("hook", "MH_EnableHook failed: %s", MH_StatusToString(st));
            MH_DisableHook(MH_ALL_HOOKS);
            g_creationLive.store(false, std::memory_order_release);
            g_patched.store(false, std::memory_order_release);
            return false;
        }
    } catch (...) {
        RTG_LOGE("hook", "install threw");
        return false;
    }
    g_epoch.fetch_add(1, std::memory_order_relaxed);   // every known context reads its state again at its next call
    g_answeredMaps.store(0, std::memory_order_relaxed);
    g_device.store(nullptr, std::memory_order_release);   // one kept through a suspension may be gone by now
    contentsUnseenUntilNow();   // uploads went by unseen while the hooks were out
    g_noSubstitute.store(false);
    g_creationLive.store(false, std::memory_order_release);   // 'live' covers creation from here
    g_patched.store(true, std::memory_order_release);
    g_listenersPaused.store(false);
    g_installed.store(true, std::memory_order_release);
    g_live.store(safety::active(), std::memory_order_release);
    RTG_LOGI("hook", "hooks installed");
    return true;
}

namespace {
// keepCreation: the device's Create* hooks stay in and go on recording what Arma makes (shader keys,
// buffer and texture content keys), so the next mission knows objects made between missions.
void removeHooks(bool keepCreation) {
    std::lock_guard<std::mutex> guard(g_installLock);
    if (!g_patched.load(std::memory_order_acquire)) return;
    // Arma may be between a Map that was handed our memory and its Unmap. The Unmap hook must still be
    // there to carry the bytes forward, so no new such map starts and the open ones are waited for.
    // Flag stored, then count read, both seq_cst: see beginConstantBufferMap.
    g_noSubstitute.store(true);
    int32_t open = g_substituted.load();
    // A map that outlasted an earlier wait (Arma never unmapped it) is not waited for again; if it has
    // ended since, the count has gone down and so does what is allowed for.
    if (g_stuckMaps > open) g_stuckMaps = open > 0 ? open : 0;
    const ULONGLONG until = GetTickCount64() + 2000;
    while (open > g_stuckMaps && GetTickCount64() < until) {
        Sleep(0);
        open = g_substituted.load();
    }
    if (open > g_stuckMaps) {
        RTG_LOGE("hook", "a constant buffer was still mapped with our memory after 2 s; its contents may be lost");
        g_stuckMaps = open;
    }
    g_live.store(false, std::memory_order_release);
    // A trip sets safety's state and then clears g_creationLive (setLive). Asking safety again after
    // our store means one of the two always sees the other: the flag cannot stay on after a trip.
    bool keep = keepCreation && safety::active();
    g_creationLive.store(keep);
    if (keep && !safety::active()) {
        g_creationLive.store(false);
        keep = false;
    }
    if (keep) {
        for (void* target : g_usageTargets) MH_QueueDisableHook(target);
        MH_ApplyQueued();   // one pass with other threads suspended
    } else {
        MH_DisableHook(MH_ALL_HOOKS);
        g_patched.store(false, std::memory_order_release);
    }
    // Trampolines are kept (no MH_Uninitialize): a thread may still be inside a detour and about to call one.
    g_installed.store(false, std::memory_order_release);
    // Suspended: Arma's device stays known (as an address to compare, never used), so only what it
    // creates is noted. install() forgets it and the first Present after that finds it again.
    if (!keep) g_device.store(nullptr, std::memory_order_release);
    g_swapChain.store(nullptr, std::memory_order_release);
    if (keep) RTG_LOGI("hook", "hooks removed, except the ones that note what Arma creates");
    else RTG_LOGI("hook", "hooks removed; Arma's D3D11 functions are as they were");
}
}  // namespace

void uninstall() { removeHooks(false); }
void suspend() { removeHooks(true); }
bool anyHookIn() { return g_patched.load(std::memory_order_acquire); }

bool installed() { return g_installed.load(std::memory_order_acquire); }

ID3D11Device* armaDevice() { return g_installed.load(std::memory_order_acquire) ? g_device.load(std::memory_order_acquire) : nullptr; }
IDXGISwapChain* armaSwapChain() { return g_swapChain.load(std::memory_order_acquire); }

void addListener(Listener* l) {
    if (!l) return;
    std::lock_guard<std::mutex> guard(g_listenerLock);
    const ListenerSet* old = g_listeners.load(std::memory_order_acquire);
    if (old->count >= kMaxListeners) {
        RTG_LOGE("hook", "too many listeners");
        return;
    }
    for (uint32_t i = 0; i < old->count; ++i)
        if (old->listener[i] == l) return;
    ListenerSet* set = new ListenerSet(*old);
    set->listener[set->count] = l;
    set->interests[set->count] = l->interests();
    set->anyInterest |= set->interests[set->count];
    ++set->count;
    g_listeners.store(set, std::memory_order_release);
}

void removeListener(Listener* l) {
    std::lock_guard<std::mutex> guard(g_listenerLock);
    const ListenerSet* old = g_listeners.load(std::memory_order_acquire);
    ListenerSet* set = new ListenerSet();
    for (uint32_t i = 0; i < old->count; ++i) {
        if (old->listener[i] == l) continue;
        set->listener[set->count] = old->listener[i];
        set->interests[set->count] = old->interests[i];
        set->anyInterest |= old->interests[i];
        ++set->count;
    }
    g_listeners.store(set, std::memory_order_release);
}

const BoundState* boundState(ID3D11DeviceContext* c) {
    const ThreadData& t = t_thread;
    const ContextState* s = t.lastContext == c ? t.lastState : contexts().find(c);
    return s ? &s->bound : nullptr;
}

bool pauseListeners(uint32_t timeoutMs) {
    g_listenersPaused.store(true);
    // Callbacks mark themselves with a plain store and then read the flag just set. This makes every
    // such store visible: after it, a callback either shows in the counts below or has seen the flag.
    FlushProcessWriteBuffers();
    const FlightSlot* own = t_thread.flight;
    const ULONGLONG until = GetTickCount64() + timeoutMs;
    for (;;) {
        bool busy = g_flightShared.load() != 0;
        for (const FlightSlot& slot : g_flight)
            if (&slot != own && slot.busy.load(std::memory_order_acquire) != 0) busy = true;
        if (!busy) return true;
        if (GetTickCount64() >= until) return false;
        Sleep(1);
    }
}

bool waitAnsweredMaps(uint32_t timeoutMs) {
    const ULONGLONG until = GetTickCount64() + timeoutMs;
    while (g_answeredMaps.load(std::memory_order_relaxed) > 0) {
        if (GetTickCount64() >= until) return false;
        Sleep(1);
    }
    return true;
}

void setThreadInternal(bool internal) {
    static thread_local bool t_internal = false;
    if (internal == t_internal) return;
    t_internal = internal;
    t_thread.depth += internal ? 1 : -1;
}

Bypass::Bypass() { ++t_thread.depth; }
Bypass::~Bypass() { --t_thread.depth; }

namespace detail {
ContextState* currentContext() { return t_thread.lastState; }

void forEachContext(void (*fn)(ContextState&, void*), void* user) {
    contexts().forEach([&](const void*, ContextState& s) {
        if (s.ours.load(std::memory_order_relaxed)) fn(s, user);
    });
}

std::shared_ptr<const std::vector<uint8_t>> constantBufferNow(ContextState& s, ResourceRecord* rec) {
    if (s.deferred) {
        for (size_t i = s.cbUploads.size(); i-- > 0;)
            if (s.cbUploads[i].first == rec) return s.cbUploads[i].second;
    }
    return rec->latest();
}

void setCallTiming(bool on) { g_timing.store(on, std::memory_order_relaxed); }

int64_t timingSelfTicks() {
    int64_t known = g_timingSelfTicks.load(std::memory_order_relaxed);
    if (known >= 0) return known;
    constexpr int kRounds = 2048;
    ContextCounters counters;
    for (int i = 0; i < kRounds; ++i) {
        CallScope scope(&counters, CallOther);
        scope.in();
        scope.out();
    }
    known = counters.groupTicks[CallOther].load(std::memory_order_relaxed) / kRounds;
    g_timingSelfTicks.store(known, std::memory_order_relaxed);
    return known;
}

int64_t lastPresentTicks() { return g_presentTicks.load(std::memory_order_relaxed); }
void setRecording(bool on) {
    // Back on: uploads went by unseen while it was off.
    if (on && !g_recording.exchange(true, std::memory_order_relaxed)) contentsUnseenUntilNow();
    else if (!on) g_recording.store(false, std::memory_order_relaxed);
}
// Called once per frame by the recorder: also where the frame's instance-buffer budget starts again.
void setKeepConstantBuffers(bool on) {
    g_keepCb.store(on, std::memory_order_relaxed);
    g_instanceBudget.store(kInstanceBytesPerFrame, std::memory_order_relaxed);
}
int64_t instanceBudgetLeft() { return g_instanceBudget.load(std::memory_order_relaxed); }

void substitutedMapLost() { g_substituted.fetch_sub(1); }

void resourceDestroyed(void* resource) {
    if (!g_live.load(std::memory_order_relaxed)) return;
    fanOut(InterestResourceReleased, [&](Listener& l) { l.onResourceReleased(resource); });
}

// safety::trip ends up here: from the next call on, every hook is a plain jump to the original.
void setLive(bool live) {
    g_live.store(live && g_installed.load(std::memory_order_acquire), std::memory_order_release);
    if (!live) g_creationLive.store(false);
}
}  // namespace detail

}  // namespace rtg::hook
