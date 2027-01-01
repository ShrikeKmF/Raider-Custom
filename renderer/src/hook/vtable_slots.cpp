// Built with CINTERFACE so the SDK headers declare the vtables as plain structs; offsetof then gives
// each method's slot. Nothing else in this file may use the D3D11 C++ interfaces.
#define CINTERFACE
#define D3D11_NO_HELPERS
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <cstddef>
#include "hook/vtable_slots.h"

namespace rtg::hook::slots {
#define X(name) const unsigned ctx_##name = static_cast<unsigned>(offsetof(ID3D11DeviceContextVtbl, name) / sizeof(void*));
RTG_CTX_METHODS(X)
#undef X
#define X(name) const unsigned dev_##name = static_cast<unsigned>(offsetof(ID3D11DeviceVtbl, name) / sizeof(void*));
RTG_DEV_METHODS(X)
#undef X
const unsigned sc_Present = static_cast<unsigned>(offsetof(IDXGISwapChainVtbl, Present) / sizeof(void*));
const unsigned sc_ResizeBuffers = static_cast<unsigned>(offsetof(IDXGISwapChainVtbl, ResizeBuffers) / sizeof(void*));
const unsigned sc_Present1 = static_cast<unsigned>(offsetof(IDXGISwapChain1Vtbl, Present1) / sizeof(void*));
const unsigned ctx_count = static_cast<unsigned>(sizeof(ID3D11DeviceContextVtbl) / sizeof(void*));
const unsigned ctx1_count = static_cast<unsigned>(sizeof(ID3D11DeviceContext1Vtbl) / sizeof(void*));
const unsigned dev_count = static_cast<unsigned>(sizeof(ID3D11DeviceVtbl) / sizeof(void*));
const unsigned sc_count = static_cast<unsigned>(sizeof(IDXGISwapChainVtbl) / sizeof(void*));
const unsigned sc1_count = static_cast<unsigned>(sizeof(IDXGISwapChain1Vtbl) / sizeof(void*));
}  // namespace rtg::hook::slots
