// Package 3: D3D12 device next to Arma's D3D11 device, on the same adapter, sharing textures and fences.
#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct ID3D12Device;
struct ID3D12Resource;
struct ID3D12CommandQueue;

namespace rtg::interop {

bool init(ID3D11Device* armaDevice);   // creates the D3D12 device on the same adapter (LUID match), Agility SDK
void shutdown();
bool ready();
ID3D12Device* device12();
ID3D12CommandQueue* queue12();

// Resizes the shared textures to the back buffer size. Called from the Resize hook.
bool resize(uint32_t width, uint32_t height, uint32_t dxgiFormat);

// Shared colour target the renderer draws into (D3D12 side), and its D3D11 view.
ID3D12Resource* sceneColor12();
ID3D11Texture2D* sceneColor11();
// Arma's own 3D image, copied out just before the interface draws (for comparison and fallback).
ID3D11Texture2D* armaScene11();

// Fences: the renderer signals 'rendered' with the frame number; the D3D11 side waits before composing.
void signalRendered12(uint64_t frame);
bool waitRendered11(ID3D11DeviceContext* ctx, uint64_t frame);   // GPU-side wait, never blocks the CPU

// Composes before the first interface draw: copies sceneColor11 over Arma's 3D image when the switch is on.
void composeBeforeUi(ID3D11DeviceContext* ctx, uint64_t frame);

}  // namespace rtg::interop
