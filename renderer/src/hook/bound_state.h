// The pipeline state of one D3D11 context as the hooks last saw it set.
#pragma once
#include "hook/hooks.h"
#include "hook/registry.h"

namespace rtg::hook {

// Arguments of the draw call being handled; valid during onDraw / onDrawDone.
struct DrawCall {
    uint32_t vertexCount = 0, indexCount = 0, instanceCount = 1, startIndex = 0, startVertex = 0, startInstance = 0;
    int32_t baseVertex = 0;
    bool indexed = false, indirect = false, autoCount = false;
};

struct BoundState {
    // A DrawRecord kept filled in as state is set (shaders, layout, topology, buffers, PS textures, state ids),
    // so recording a draw is one copy plus the draw's own numbers.
    DrawRecord proto;
    const ShaderRecord* shader[5] = {};           // vs ps gs hs ds; null when unbound or created before the hooks
    void* shaderObject[5] = {};
    ResourceRecord* cb[3][kCbSlots] = {};         // vs ps gs
    uint64_t vsSrv[kSrvSlots] = {};               // resource ids bound to VS / GS textures (not part of DrawRecord)
    uint64_t gsSrv[kSrvSlots] = {};
    uint64_t colorTargets[4] = {};
    uint64_t depthTarget = 0;
    uint32_t targetWidth = 0, targetHeight = 0, targetSamples = 1, colorFormat = 0, depthFormat = 0;
    bool targetIsBackBuffer = false;
    float viewport[4] = {};                       // x, y, width, height of viewport 0
    DrawCall draw;
    bool deferred = false;
};

}  // namespace rtg::hook
