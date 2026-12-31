// Packages 6-9: the new D3D12 renderer. Runs on its own thread; never on Arma's.
#pragma once
#include "capture/frame_data.h"
#include <cstdint>

struct ID3D12Device;

namespace rtg {

struct RenderTargetInfo {
    uint32_t width = 0, height = 0;
    uint32_t format = 0;            // DXGI_FORMAT of Arma's back buffer
};

class Renderer {
public:
    bool init(ID3D12Device* device);
    void shutdown();
    void resize(const RenderTargetInfo& rt);
    // Renders the scene for this snapshot into the shared colour texture (d3d12/interop.h) and signals the fence.
    // Static world from MapDb + AssetCache; moving world, effects and particles from the snapshot.
    void renderFrame(const FrameSnapshot& frame);
    struct Stats { double gpuMs = 0, cpuMs = 0; uint32_t instancesDrawn = 0, instancesCulled = 0, unknownMaterials = 0; };
    Stats lastStats() const;
};
Renderer& renderer();

}  // namespace rtg
