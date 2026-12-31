// Shared between interop.cpp and image_diff.cpp. Not for other modules.
#pragma once
#include <cstdint>
#include <mutex>
#include <d3d12.h>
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

}  // namespace rtg::interop::detail
