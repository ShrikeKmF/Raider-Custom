// D3D11/DXGI hooks (MinHook on vtable entries found through a throwaway device and swap chain).
// Covers the immediate context and deferred contexts (Arma 2.20+ records on worker threads);
// ExecuteCommandList is hooked so deferred draws are attributed in submission order.
#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;

namespace rtg::hook {

bool install();       // idempotent; false if any required hook failed (then everything stays off)
void uninstall();
bool installed();

ID3D11Device* armaDevice();         // valid after the first Present
IDXGISwapChain* armaSwapChain();

// Listener interface. Called on the thread that made the D3D11 call. Keep them cheap.
// Returning false from onDraw skips the draw (cut-over); everyone else must return true.
struct Listener {
    virtual ~Listener() = default;
    virtual void onPresentBegin(IDXGISwapChain*) {}
    virtual void onPresentEnd(IDXGISwapChain*) {}
    virtual void onResize(IDXGISwapChain*, uint32_t w, uint32_t h) {}
    virtual bool onDraw(ID3D11DeviceContext*, uint32_t drawIndexInFrame) { return true; }
    virtual void onTargetsChanged(ID3D11DeviceContext*) {}
    virtual void onShaderCreated(const void* bytecode, size_t size, int stage, void* shaderObject) {}
    // kind: 0 buffer, 1 texture2D, 2 texture3D. desc is the D3D11_*_DESC; init is the D3D11_SUBRESOURCE_DATA array or null.
    virtual void onResourceCreated(void* resource, int kind, const void* desc, const void* init) {}
    virtual void onResourceReleased(void* resource) {}
    virtual void onBufferWrite(ID3D11DeviceContext*, void* resource, const void* data, size_t size) {}
    // Readbacks: Arma asking the GPU for answers (queries, staging maps). See cutover/policy.h.
    virtual bool onGetData(ID3D11DeviceContext*, void* async, void* data, uint32_t size, int* hresultOut) { return false; } // true = answered
    virtual bool onMapRead(ID3D11DeviceContext*, void* resource, void* mappedOut, int* hresultOut) { return false; }
};
void addListener(Listener*);    // before install() or from the render thread only
void removeListener(Listener*);

// Current bound state of a context, kept by the hooks (shaders, VB/IB, CBs, SRVs, targets, viewport).
struct BoundState;
const BoundState* boundState(ID3D11DeviceContext*);

}  // namespace rtg::hook
