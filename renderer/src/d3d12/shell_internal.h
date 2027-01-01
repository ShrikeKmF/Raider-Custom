// Shared between interop.cpp and image_diff.cpp. Not for other modules.
#pragma once
#include <cstdint>
#include <mutex>
#include <d3d11_4.h>
#include <d3d12.h>
#include "capture/frame_data.h"
#include <wrl/client.h>

namespace rtg::interop::detail {

// Second D3D12 queue: scene copies into the shared texture and the image-difference tool run here,
// one after the other, so they never read a texture the other is writing.
ID3D12CommandQueue* shellQueue();
std::mutex& shellSubmitMutex();          // hold while submitting to the shell queue
uint64_t signalShellDone();              // Signal(copyDoneFence, next value); returns the value
void waitShellDone(uint64_t value);      // CPU wait; never call on Arma's threads

ID3D12Fence* composedFence12();

// Stops composeBeforeUi writing Arma's image copy and returns the 'composed' fence value after
// which that texture is stable. Pair with unlockArmaScene.
uint64_t lockArmaScene();
void unlockArmaScene();

// The shared scene texture that currently holds the newest finished image (null if none).
Microsoft::WRL::ComPtr<ID3D12Resource> publishedScene12();

// Keeps an object alive until the shell queue has finished everything submitted so far.
void retire(Microsoft::WRL::ComPtr<IUnknown> object);

// --- Injection (inject.cpp) ---
struct InjectSource {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> color, depth;   // our shared textures, never Arma's
    uint32_t width = 0, height = 0, colorFormat = 0;
    bool reversedZ = false, armaReversedZ = false;
    float depthScale = 1.0f, depthBias = 0.0f;   // Arma's depth = ours * scale + bias
    uint64_t waitValue = 0, composeValue = 0;
};
ID3D11Device* device11();
// Picks the image for this frame and reserves it against being overwritten. After true, endInject
// must be called (it releases the reservation on the GPU timeline).
bool beginInject(uint64_t recordingFrame, InjectSource& out, const char*& whyNot);
void waitForImage(ID3D11DeviceContext4* ctx, const InjectSource& source);
void endInject(ID3D11DeviceContext4* ctx, const InjectSource& source, uint64_t recordingFrame, bool drew);
void countInjectRefused();
bool injectReadyLocked(uint64_t frame);
bool injectBody(ID3D11DeviceContext* immediate, uint64_t recordingFrame, PassKind next);   // true = image drawn
void releaseInjectObjects();

}  // namespace rtg::interop::detail
