// Per-context data owned by the hooks. One per ID3D11DeviceContext address, reused in place.
// Internal to hook/, capture/, probe/ and cutover/.
#pragma once
#include "hook/bound_state.h"
#include <atomic>
#include <memory>
#include <vector>

struct ID3D11DeviceContext;

namespace rtg::capture { struct ContextCapture; }

namespace rtg::hook {

struct ActiveMap {
    void* resource = nullptr;
    ResourceRecord* rec = nullptr;
    void* data = nullptr;                  // where Arma writes: the driver's memory, or the record's shadow when 'real' is set
    void* real = nullptr;                  // the driver's memory, when Arma was handed the shadow instead
    uint32_t size = 0;                     // bytes to carry forward to 'real' at Unmap (the buffer's width at Map)
    uint32_t subresource = 0;
    bool answered = false;   // a listener answered the Map; the original was not called, so Unmap must not be either
    // Deferred contexts: Arma was handed this instead of the record's shadow (two contexts may map one
    // buffer at once). At Unmap it goes to the driver's memory and then into the context's uploads.
    std::shared_ptr<std::vector<uint8_t>> own;
};

// Hooked calls in groups, so a timed frame says where our time goes.
enum CallGroup : int { CallOther = 0, CallUpload, CallDraw, CallSetConstants, CallSetResources, CallSetShader, CallSetState, kCallGroups };

// Counters are written by the thread using the context and read at Present by the immediate thread;
// relaxed atomics make that defined without a lock prefix on the writes.
struct ContextCounters {
    std::atomic<int64_t> ticksTotal{0};    // inside hooked calls, processor counter ticks (only on timed frames)
    std::atomic<int64_t> ticksOriginal{0}; // of that, inside the original D3D11 function
    std::atomic<uint32_t> calls{0}, draws{0}, dispatches{0}, clears{0}, writes{0};
    std::atomic<int64_t> groupTicks[kCallGroups] = {};   // our share of ticksTotal (total less original), by CallGroup
    std::atomic<uint32_t> groupCalls[kCallGroups] = {};
    std::atomic<uint64_t> cbBytes{0};      // constant-buffer bytes copied by the hooks
    template <class T, class V> static void add(std::atomic<T>& a, V v) { a.store(a.load(std::memory_order_relaxed) + static_cast<T>(v), std::memory_order_relaxed); }
};

struct ContextState {
    BoundState bound;
    ID3D11DeviceContext* context = nullptr;
    std::atomic<bool> ours{false};          // belongs to Arma's device (not to an overlay or a device of ours)
    bool deferred = false;
    uint32_t epoch = 0;                     // hooks.cpp: which install of the hooks last read this context's state
    uint32_t drawIndex = 0;                 // draws issued on this context since Present (immediate) or since Finish (deferred)
    ActiveMap maps[16];
    uint32_t mapCount = 0;
    ContextCounters counters;
    // Deferred contexts: constant buffers uploaded in the list being recorded. Looked up before the
    // record's own contents, and applied to the records when the list is executed.
    std::vector<std::pair<ResourceRecord*, std::shared_ptr<const std::vector<uint8_t>>>> cbUploads;
    QueryRecord* openQueries[4] = {};       // occlusion queries and predicates between Begin and End
    std::unique_ptr<capture::ContextCapture, void (*)(capture::ContextCapture*)> capture{nullptr, nullptr};
};

namespace detail {
// The context whose hooked call is being handled on this thread (set for the length of a listener callback).
ContextState* currentContext();
// Every context seen so far; fn runs under the registry lock, at Present only.
void forEachContext(void (*fn)(ContextState&, void*), void* user);
// Contents of a constant buffer as this context sees it now.
std::shared_ptr<const std::vector<uint8_t>> constantBufferNow(ContextState& s, ResourceRecord* rec);
// Per-call timing on/off (timed frames). Costs four reads of the processor's counter per hooked call while on.
void setCallTiming(bool on);
// What timing itself adds to one call's measured hook time, in counter ticks: measured once by timing
// a hook that does nothing, in a loop. An estimate (warm caches, no original call in between).
int64_t timingSelfTicks();
// Counter ticks our listeners took at the start of the newest Present (the recorder, the probe, the renderer).
int64_t lastPresentTicks();
// Recording switched fully off: hooks still track state, but upload shadows and listeners for draws are skipped.
void setRecording(bool on);
// Constant-buffer contents are kept (copied at every upload) only while this is on: every frame for the
// renderer, sampled frames only for the probe. Off, an upload costs a lookup and a flag.
void setKeepConstantBuffers(bool on);
// Bytes of instance-buffer contents the hooks may still copy this frame (see ResourceRecord::instanceStream).
// Each DISCARD map of such a buffer costs its whole width; past the budget those maps are left alone
// and the buffer's contents count as unknown.
int64_t instanceBudgetLeft();
// False makes every hook a plain jump to the original (safety::trip). True only has effect while installed.
void setLive(bool live);
// A constant buffer died or was registered anew while Arma still held our memory for it: that map is
// over without an Unmap. Keeps the count of such maps right.
void substitutedMapLost();
// Called when D3D11 destroys a tracked resource.
void resourceDestroyed(void* resource);
}  // namespace detail

}  // namespace rtg::hook
