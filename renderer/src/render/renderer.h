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

    // --- added by render/ (packages 6-9) ---
    // init() starts the renderer's own thread, which calls renderFrame() for each new snapshot from
    // frameExchange(). wake() tells it a snapshot is ready (call it after Present); without it the
    // thread still looks every couple of milliseconds.
    void wake();

    // Development only: show the new image even when it does not cover the whole frame (things the
    // renderer cannot draw yet are then missing instead of the frame falling back to Arma's image).
    // Off by default, because a missing bush or missing smoke changes what a player can see.
    void setAllowPartialImage(bool allow);

    enum Stage { StageCull0, StageDraw0, StageHiZCull1, StageDraw1, StageEffects, StageFinish, StageCount };
    struct DetailedStats {
        uint64_t frame = 0;
        bool imageComplete = false;         // the frame was handed to the shell as a full replacement
        const char* reason = "";            // why not, in plain words (static string)
        double gpuStageMs[StageCount] = {}; // GPU timestamp queries, two frames old
        double cpuFrameMs = 0;              // render thread, wall time for the frame
        double threadMs[32] = {};           // CPU time per thread that worked on the frame (render thread and job workers)
        uint32_t threadCount = 0;
        uint32_t instances = 0, instancesVisible = 0, clustersDrawn = 0, drawsDropped = 0;
        uint32_t movingItems = 0, effectDraws = 0;
        uint32_t worldDraws = 0, coveredByStatic = 0, loading = 0, notUnderstood = 0, keptByArma = 0;
        uint32_t staticObjects = 0, staticModelsUsed = 0, staticModelsReady = 0;
        uint32_t meshesLoading = 0, texturesLoading = 0, meshesFailed = 0, unknownMaterials = 0;
        uint64_t geometryBytes = 0, textureBytes = 0;
        uint32_t drawnOnTopByArma = 0;      // cut-over: Arma's own draws after the injection point
        bool injectable = false;            // the frame may go into Arma's targets at the injection point
        bool lightFromArma[5] = {};         // sun colour, ambient, ground ambient, fog colour, exposure read from Arma's buffers
    };
    DetailedStats detailedStats() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};
Renderer& renderer();

}  // namespace rtg
