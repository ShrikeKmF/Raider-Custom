// Structures shared with the shaders. Each one mirrors a struct of the same name in
// shaders/common.hlsli; change both together.
#pragma once
#include <cstdint>

namespace rtg::render {

constexpr uint32_t kNone = 0xFFFFFFFFu;

// Instance flags.
constexpr uint32_t kInstHidden = 1;        // not drawn (hidden or destroyed map object, or free slot)
constexpr uint32_t kInstStaticSpace = 2;   // world matrix is in map space; the frame's static offset is added
constexpr uint32_t kInstSkinned = 4;
constexpr uint32_t kInstNoCull = 8;        // bounds unknown: always drawn

// Material families (shader_table.json "material").
enum MaterialFamily : uint32_t {
    FamilyPlain = 0,          // fallback for "unknown": lit by vertex normal, albedo if one is bound
    FamilyNormalSpecular,
    FamilyLayeredBuilding,
    FamilyFoliage,            // alpha_cutout_foliage, with wind
    FamilySkin,
    FamilyGlass,
    FamilyTerrain,
    FamilyEffectAlpha,        // captured particle / decal draws, alpha blended
    FamilyEffectAdditive,
    FamilyCount
};

// Draw bins: one indirect argument list and one pipeline per bin.
enum DrawBin : uint32_t { BinOpaque = 0, BinAlphaTest = 1, BinBlend = 2, BinCount = 3 };

// Material flags. The low two bits are the draw bin.
constexpr uint32_t kMatBinMask = 3;
constexpr uint32_t kMatNormalInAG = 4;     // normal map keeps X in alpha and Y in green

// Vertex attribute formats the vertex shader can decode (from DXGI formats in shader_table.json).
enum VertexFormat : uint32_t {
    VfNone = 0, VfFloat1, VfFloat2, VfFloat3, VfFloat4, VfHalf2, VfHalf4, VfUnorm8x4, VfSnorm8x4, VfUint8x4,
    VfSnorm16x2, VfSnorm16x4, VfUnorm16x2, VfUnorm16x4, VfUint16x4, VfUnorm10_2,
    VfSint16x2                 // whole numbers; texture coordinates in this form need the part's uv rows
};

struct GpuInstance {            // 64 bytes
    float world[12];            // three rows: axis.xyz, translation
    uint32_t model, material, flags, dyn;
};
struct GpuDynamic {             // 64 bytes: only moving instances have one
    float prevWorld[12];
    uint32_t boneOffset, prevBoneOffset, boneCount, pad;
};
struct GpuModel {               // 32 bytes
    float sphere[4];            // model space; radius 0 = unknown
    uint32_t firstLod, lodCount, flags, pad;
};
struct GpuLod { uint32_t firstRange, rangeCount; float error; uint32_t pad; };
struct GpuRange { uint32_t firstCluster, clusterCount; };
struct GpuCluster {             // 32 bytes
    float sphere[4];
    uint32_t firstIndex, indexCount, part, pad;
};
struct GpuAttr { uint32_t offset, format; };
constexpr uint32_t kPartUvRows = 1;   // uvRow0/1 turn the stored texture coordinate into uv
struct GpuPart {                // 112 bytes
    uint32_t vbSrv, vertexOffset, stride, material;
    GpuAttr position, normal, tangent, uv, boneIndices, boneWeights;
    uint32_t flags, pad[3];
    float uvRow0[4], uvRow1[4]; // u = dot((s, t, 1), row0.xyw), v = dot((s, t, 1), row1.xyw)
};
struct GpuMaterial {            // 64 bytes
    uint32_t family, flags, albedo, normal;
    uint32_t specular, extra0, extra1;
    float alphaRef;
    float baseColor[4];
    float specColor[4];         // rgb, power
};
struct GpuDraw { uint32_t instance, cluster; };
struct GpuDrawArgs { uint32_t drawId, indexCount, instanceCount, startIndex; int32_t baseVertex; uint32_t startInstance; };

// Counter slots in the counters buffer.
constexpr uint32_t kCounterDraws = 0;        // [pass * BinCount + bin], 6 slots
constexpr uint32_t kCounterCandidates0 = 6;  // (instance, cluster) pairs for pass 0
constexpr uint32_t kCounterRetest = 7;       // instances pass 0 found hidden by last frame's depth
constexpr uint32_t kCounterCandidates1 = 8;  // pairs for pass 1
constexpr uint32_t kCounterVisibleInstances = 9;
constexpr uint32_t kCounterCount = 16;

// Frame flags.
constexpr uint32_t kFrameReversedZ = 1;
constexpr uint32_t kFramePrevHiZValid = 2;
constexpr uint32_t kFrameEncodeGamma = 4;    // colour target is not an sRGB format

struct FrameConstants {
    float viewProj[16];
    float prevViewProj[16];
    float frustum[6][4];
    float staticOffset[4];       // xyz: added to map-space positions to reach Arma's render space
    float prevStaticOffset[4];
    float cameraPos[4];          // render space
    float sunDir[4];             // xyz towards the sun; w night factor 0..1
    float sunColor[4];           // rgb; w overcast
    float ambientSky[4];
    float ambientGround[4];
    float fogColor[4];           // rgb; w density per metre
    float viewport[2], invViewport[2];
    float hizSize[2];
    uint32_t hizMips, flags;
    float projScale, lodErrorPixels, lodBasePixels, time;
    float prevTime, windStrength, exposure, pad0;
    uint32_t instanceCount, staticInstanceCount, maxCandidates, maxRetest;
    uint32_t maxDraws[BinCount];
    uint32_t pad1;
    uint32_t binBase[2 * BinCount];   // first draw slot of (pass, bin)
    uint32_t pad2[2];
    // Indices into the resource descriptor heap.
    uint32_t staticInstancesSrv, movingInstancesSrv, dynamicsSrv, bonesSrv;
    uint32_t modelsSrv, lodsSrv, rangesSrv, clustersSrv;
    uint32_t partsSrv, materialsSrv, drawsSrv, drawsUav;
    uint32_t argsUav, countersUav, candidates0Uav, candidates1Uav;
    uint32_t retestUav, dispatchArgsUav, hizSrv, depthSrv;
    uint32_t effectDrawsSrv, pad3[3];
};
// Sizes the shaders rely on (dxc reports the same for shaders/common.hlsli).
static_assert(sizeof(FrameConstants) == 576, "FrameConstants must match common.hlsli");
static_assert(sizeof(GpuInstance) == 64 && sizeof(GpuDynamic) == 64 && sizeof(GpuModel) == 32 && sizeof(GpuCluster) == 32, "see common.hlsli");
static_assert(sizeof(GpuPart) == 112 && sizeof(GpuMaterial) == 64 && sizeof(GpuDrawArgs) == 24, "see common.hlsli");

}  // namespace rtg::render
