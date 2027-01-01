// D3D11/DXGI hooks (MinHook on vtable entries found through a throwaway device and swap chain).
// Covers the immediate context and deferred contexts (Arma 2.20+ records on worker threads);
// ExecuteCommandList is hooked so deferred draws are attributed in submission order.
#pragma once
#include <cstdint>
#include <cstddef>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;

namespace rtg::hook {

bool install();       // idempotent; false if any required hook failed (then everything stays off)
void uninstall();     // every hook out
// Added by the hook owner. Between missions: every hook out except the device's Create* hooks, which go on
// noting what Arma creates (they only record; nothing Arma does is changed). A safety trip takes them
// out of use at once; uninstall() removes them.
void suspend();
bool anyHookIn();     // some hook is physically in Arma's functions: installed, suspended, or passive after a safety trip
bool installed();

ID3D11Device* armaDevice();         // valid after the first Present
IDXGISwapChain* armaSwapChain();

// Which Listener callbacks a listener wants; see Listener::interests(). (Added by the hook owner.)
enum Interest : uint32_t {
    InterestPresent = 1u << 0,        // onPresentBegin/End, onResize
    InterestDraw = 1u << 1,           // onDraw
    InterestDrawDone = 1u << 2,
    InterestTargets = 1u << 3,
    InterestShaderCreated = 1u << 4,
    InterestResourceCreated = 1u << 5,
    InterestResourceReleased = 1u << 6,
    InterestBufferWrite = 1u << 7,    // constant buffers always; other buffers only while some listener asks for this
    InterestReadbackAnswer = 1u << 8, // onGetData, onMapRead
    InterestReadbackSeen = 1u << 9,   // onReadback
    InterestCommandLists = 1u << 10,
    InterestQueryScope = 1u << 11,
    InterestCopy = 1u << 12,
    InterestAll = 0xFFFFFFFFu
};

// Listener interface. Called on the thread that made the D3D11 call. Keep them cheap.
// Returning false from onDraw skips the draw (cut-over); everyone else must return true.
struct Listener {
    virtual ~Listener() = default;
    virtual void onPresentBegin(IDXGISwapChain*) {}
    virtual void onPresentEnd(IDXGISwapChain*) {}
    virtual void onResize(IDXGISwapChain*, uint32_t /*w*/, uint32_t /*h*/) {}
    virtual bool onDraw(ID3D11DeviceContext*, uint32_t /*drawIndexInFrame*/) { return true; }
    virtual void onTargetsChanged(ID3D11DeviceContext*) {}
    virtual void onShaderCreated(const void* /*bytecode*/, size_t /*size*/, int /*stage*/, void* /*shaderObject*/) {}
    // kind: 0 buffer, 1 texture2D, 2 texture3D. desc is the D3D11_*_DESC; init is the D3D11_SUBRESOURCE_DATA array or null.
    virtual void onResourceCreated(void* /*resource*/, int /*kind*/, const void* /*desc*/, const void* /*init*/) {}
    virtual void onResourceReleased(void* /*resource*/) {}
    virtual void onBufferWrite(ID3D11DeviceContext*, void* /*resource*/, const void* /*data*/, size_t /*size*/) {}
    // Readbacks: Arma asking the GPU for answers (queries, staging maps). See cutover/policy.h.
    virtual bool onGetData(ID3D11DeviceContext*, void* /*async*/, void* /*data*/, uint32_t /*size*/, int* /*hresultOut*/) { return false; } // true = answered
    virtual bool onMapRead(ID3D11DeviceContext*, void* /*resource*/, void* /*mappedOut*/, int* /*hresultOut*/) { return false; }

    // --- Added by the hook owner. New entries go at the end so the order above never changes. ---
    // Which callbacks this listener wants (Interest bits). The hooks skip listeners that did not ask,
    // so a listener that only cares about Present costs nothing per draw.
    virtual uint32_t interests() const { return InterestAll; }
    // After the draw's original call returned (or was skipped). Immediate and deferred contexts.
    virtual void onDrawDone(ID3D11DeviceContext*, uint32_t /*drawIndexInFrame*/) {}
    // A readback that was NOT answered by a listener, after the original call succeeded.
    // kind 0: GetData, data/size = the result. kind 1: Map for reading, data = D3D11_MAPPED_SUBRESOURCE*, size = subresource.
    virtual void onReadback(ID3D11DeviceContext*, int /*kind*/, void* /*object*/, const void* /*data*/, uint32_t /*size*/) {}
    // Deferred context finished a command list; the immediate context is about to execute one.
    virtual void onFinishCommandList(ID3D11DeviceContext*, void* /*commandList*/) {}
    virtual void onExecuteCommandList(ID3D11DeviceContext*, void* /*commandList*/) {}
    // Begin (begin=true) or End of a query or predicate on this context.
    virtual void onQueryScope(ID3D11DeviceContext*, void* /*async*/, bool /*begin*/) {}
    // CopyResource / CopySubresourceRegion / ResolveSubresource writing into dstResource.
    virtual void onCopy(ID3D11DeviceContext*, void* /*dstResource*/, void* /*srcResource*/) {}
};

void addListener(Listener*);    // before install() or from the render thread only
void removeListener(Listener*);

// Current bound state of a context, kept by the hooks (shaders, VB/IB, CBs, SRVs, targets, viewport).
struct BoundState;
const BoundState* boundState(ID3D11DeviceContext*);

// --- Added by the hook owner ---
// While a listener callback runs, D3D11 calls it makes on the same thread go straight to the original
// (not recorded, not skipped). Code of ours that calls Arma's device or context from anywhere else must
// say so, or its calls would be taken for Arma's:
//  - a thread that is ours for its whole life calls setThreadInternal(true) once (job workers already do);
//  - code running on one of Arma's threads outside a listener wraps its calls in a Bypass.
// Changing pipeline state under a bypass and not putting it back leaves BoundState wrong; restore what you change.
void setThreadInternal(bool internal);
// Stops listener callbacks: none is started from now on, and the call returns when none is running any
// more on another thread (true), or after timeoutMs with one still running (false). Only then may
// anything a listener uses be freed. install() lets callbacks run again.
bool pauseListeners(uint32_t timeoutMs);
// After pauseListeners and before uninstall: waits until every Map a listener answered has had its Unmap
// (the hooks swallow that Unmap; without them it would reach D3D11 for a texture that was never mapped).
// False if one is still open after timeoutMs.
bool waitAnsweredMaps(uint32_t timeoutMs);
struct Bypass {
    Bypass();
    ~Bypass();
    Bypass(const Bypass&) = delete;
    Bypass& operator=(const Bypass&) = delete;
};

}  // namespace rtg::hook
