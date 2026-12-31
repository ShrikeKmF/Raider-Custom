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

// ---- Added by package 3 (the shell). Nothing above this line changed. ----

struct ID3D12Fence;

namespace rtg::interop {

// What the D3D12 device can do, filled by init().
struct Caps {
    bool agilitySdk = false;       // true when the device came from our own D3D12Core.dll (device factory)
    bool meshShaders = false;
    int shaderModel = 0;           // 0x66 = 6.6
    int bindingTier = 0;
    uint64_t dedicatedVideoMemory = 0;
};
const Caps& caps();

// The renderer hands its finished image to the shell, which copies it into the shared texture on a
// second queue (so a wait for Arma's side never stalls culling and drawing) and signals 'rendered'.
//   srcColor      the renderer's own colour target, left in COPY_SOURCE by the renderer's lists
//   srcDone/Value fence the renderer's queue signals when those lists have run
//   handled       false = the renderer could not draw this frame completely; Arma's image is kept
// Returns the value of copyDoneFence() that the renderer's queue must wait on before it writes
// srcColor again (0 = nothing was queued).
uint64_t submitSceneCopy(ID3D12Resource* srcColor, ID3D12Fence* srcDone, uint64_t srcDoneValue,
                         uint64_t frame, bool handled);
ID3D12Fence* copyDoneFence();

// Size and format the shared textures have now; generation bumps on every resize.
struct TargetInfo { uint32_t width = 0, height = 0, format = 0; uint64_t generation = 0; };
TargetInfo targetInfo();

ID3D12Resource* armaScene12();          // D3D12 side of Arma's own 3D image (see image_diff.h)
void setArmaSceneCapture(bool on);      // default on; off saves one copy per frame

// The shell's own cost on Arma's thread and on the GPU (Gate 3: under 0.3 ms CPU, 0.7 ms GPU).
struct ShellStats {
    double cpuMsAvg = 0, cpuMsMax = 0;  // time inside composeBeforeUi
    double gpuMsAvg = 0, gpuMsMax = 0;  // D3D11 timestamp queries around the wait and the copies
    uint64_t composed = 0;              // frames where the new image replaced Arma's
    uint64_t kept = 0;                  // frames where Arma's image was kept
    uint64_t samples = 0;
};
ShellStats shellStats();
void resetShellStats();

// True on a thread that is inside composeBeforeUi, so hooks can ignore the shell's own D3D11 calls.
bool insideShellCall();

}  // namespace rtg::interop
