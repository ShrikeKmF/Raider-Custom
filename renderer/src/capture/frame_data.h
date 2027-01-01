// What one Arma frame looked like on the D3D11 side, as recorded by the hooks.
// Producer: hook/ + capture/ on Arma's render thread(s). Consumers: probe/, render/, cutover/.
#pragma once
#include "core/types.h"
#include <vector>
#include <memory>

namespace rtg {

enum class PassKind : uint8_t {
    Unknown, ShadowMap, DepthPrepass, Opaque, Terrain, Vegetation, Water, Sky, Clouds,
    Transparent, Particles, PostProcess, PiP, Ui, ReadbackOnly
};

// Shader roles, learned by the probe and stored in shader_table.json (see probe/shader_table.h).
struct ShaderBinding { ShaderKey vs = 0, ps = 0, gs = 0, hs = 0, ds = 0; };

// resourceId: the ID3D11Resource* value; valid only while the frame is being recorded and handed over.
// contentKey: hash of the data the resource was created with (immutable buffers and textures); 0 if dynamic.
struct BufferRange { uint64_t resourceId = 0; Hash64 contentKey = 0; uint32_t offset = 0, size = 0, stride = 0; };

// A constant buffer's contents as uploaded for this draw (copied at Map/UpdateSubresource time).
struct CbSnapshot { uint32_t slot = 0; uint32_t stage = 0; /*0 VS 1 PS 2 GS*/ std::shared_ptr<const std::vector<uint8_t>> data; };

struct DrawRecord {
    uint32_t index = 0;            // order within the frame
    uint32_t passIndex = 0;
    ShaderBinding shaders;
    uint32_t inputLayoutId = 0;
    uint8_t topology = 0;
    BufferRange vb[4];
    BufferRange ib;                // resourceId 0 = non-indexed
    uint32_t indexFormat = 0;      // DXGI_FORMAT
    uint32_t vertexCount = 0, indexCount = 0, instanceCount = 1, startIndex = 0, startVertex = 0, baseVertex = 0, startInstance = 0;
    uint64_t srv[16] = {};         // texture resource ids bound to PS t0..t15
    TextureKey srvKey[16] = {};    // their content keys (0 if not known)
    std::vector<CbSnapshot> cbs;
    uint32_t blendId = 0, depthId = 0, rasterId = 0;
    float screenCoverage = 0;      // 0..1, estimated from viewport and bounds when known
    bool indirect = false;
    // Per-instance vertex data, only when the vertex shader's table entry has an input in a vertex-buffer
    // slot of 1 or more: instanceCount * instanceStride bytes of that slot's buffer, starting at the
    // draw's first instance (vb[instanceSlot].offset + startInstance * instanceStride). Null when the
    // bytes were not seen going into the buffer (see ResourceRecord::instanceStream); instanceSlot and
    // instanceStride are set all the same.
    std::shared_ptr<const std::vector<uint8_t>> instanceData;
    uint32_t instanceStride = 0;
    uint8_t instanceSlot = 0;
};

struct PassRecord {
    PassKind kind = PassKind::Unknown;
    uint64_t colorTargets[4] = {};
    uint64_t depthTarget = 0;
    uint32_t width = 0, height = 0;
    uint32_t firstDraw = 0, drawCount = 0;
};

// Data the SQF side sends each frame (ext command "frame"); ground truth for the camera finder.
struct ScriptFrameState {
    WorldPos cameraPos;             // positionCameraToWorld [0,0,0], ASL
    float3 cameraDir, cameraUp;
    float fovY = 0;                 // radians, from getResolution and the zoom estimate
    int viewMode = 0;               // viewmodes/view_state.h ViewMode
    float sunDir[3] = {}; float overcast = 0, fog = 0, rain = 0; double dayTime = 0;
    uint32_t frameNo = 0;           // diag_frameNo
};

struct FrameSnapshot {
    uint64_t frameNumber = 0;
    double cpuMsInD3D = 0;          // time spent inside hooked D3D11 calls this frame
    std::vector<PassRecord> passes;
    std::vector<DrawRecord> draws;
    ScriptFrameState script;
    // Camera recovered from Arma's constant buffers by the probe's finder (valid=false until found).
    struct { bool valid = false; float4x4 view, proj; WorldPos origin; } camera;
    uint32_t backbufferWidth = 0, backbufferHeight = 0;
    uint64_t uiFirstDraw = UINT32_MAX;   // index of the first interface draw; the new image is composed in before it
};

// Triple-buffered hand-off from Arma's render thread to our threads. Never blocks the producer.
// One producer. beginWrite() hands out a recycled snapshot: everything is reset except 'draws', whose
// elements from its last use are left in place so the recorder can overwrite them without touching the
// heap; the producer sets the final draws.size() before endWrite(). Consumers only ever see finished frames.
// latest() may be held as long as needed: a snapshot still referenced is never handed out again.
class FrameExchange {
public:
    FrameSnapshot& beginWrite();                  // producer
    void endWrite();
    std::shared_ptr<const FrameSnapshot> latest(); // consumers
};
FrameExchange& frameExchange();

}  // namespace rtg
