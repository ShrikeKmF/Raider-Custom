// Shared by every renderer shader (SM 6.6, resources reached through ResourceDescriptorHeap).
// The structs mirror render/gpu_types.h; change both together.
#ifndef RTG_COMMON_HLSLI
#define RTG_COMMON_HLSLI
#pragma pack_matrix(row_major)

#define RTG_NONE 0xFFFFFFFFu

#define INST_HIDDEN 1u
#define INST_STATIC_SPACE 2u
#define INST_SKINNED 4u
#define INST_NO_CULL 8u

#define FAMILY_PLAIN 0u
#define FAMILY_NORMAL_SPECULAR 1u
#define FAMILY_LAYERED_BUILDING 2u
#define FAMILY_FOLIAGE 3u
#define FAMILY_SKIN 4u
#define FAMILY_GLASS 5u
#define FAMILY_TERRAIN 6u
#define FAMILY_EFFECT_ALPHA 7u
#define FAMILY_EFFECT_ADDITIVE 8u

#define BIN_COUNT 3u
#define MAT_BIN_MASK 3u
#define MAT_NORMAL_IN_AG 4u

#define VF_NONE 0u
#define VF_FLOAT1 1u
#define VF_FLOAT2 2u
#define VF_FLOAT3 3u
#define VF_FLOAT4 4u
#define VF_HALF2 5u
#define VF_HALF4 6u
#define VF_UNORM8X4 7u
#define VF_SNORM8X4 8u
#define VF_UINT8X4 9u
#define VF_SNORM16X2 10u
#define VF_SNORM16X4 11u
#define VF_UNORM16X2 12u
#define VF_UNORM16X4 13u
#define VF_UINT16X4 14u
#define VF_UNORM10_2 15u
#define VF_SINT16X2 16u
#define PART_UV_ROWS 1u

#define COUNTER_DRAWS 0u
#define COUNTER_CANDIDATES0 6u
#define COUNTER_RETEST 7u
#define COUNTER_CANDIDATES1 8u
#define COUNTER_VISIBLE_INSTANCES 9u

#define FRAME_REVERSED_Z 1u
#define FRAME_PREV_HIZ_VALID 2u
#define FRAME_ENCODE_GAMMA 4u

struct GpuInstance { float4 r0, r1, r2; uint model, material, flags, dyn; };
struct GpuDynamic { float4 p0, p1, p2; uint boneOffset, prevBoneOffset, boneCount, pad; };
struct GpuBone { float4 r0, r1, r2; };
struct GpuModel { float4 sphere; uint firstLod, lodCount, flags, pad; };
struct GpuLod { uint firstRange, rangeCount; float error; uint pad; };
struct GpuRange { uint firstCluster, clusterCount; };
struct GpuCluster { float4 sphere; uint firstIndex, indexCount, part, pad; };
struct GpuPart {
    uint vbSrv, vertexOffset, stride, material;
    uint2 position, normal, tangent, uv, boneIndices, boneWeights;   // x byte offset, y VF_ format
    uint flags;
    uint3 pad;
    float4 uvRow0, uvRow1;   // with PART_UV_ROWS: u = dot((s, t, 1), uvRow0.xyw), v likewise
};
struct GpuMaterial {
    uint family, flags, albedo, normal;
    uint specular, extra0, extra1;
    float alphaRef;
    float4 baseColor;
    float4 specColor;   // rgb, power
};
struct GpuDraw { uint instance, cluster; };
struct GpuDrawArgs { uint drawId, indexCount, instanceCount, startIndex; int baseVertex; uint startInstance; };

struct FrameConstants {
    float4x4 viewProj;
    float4x4 prevViewProj;
    float4 frustum[6];
    float4 staticOffset;
    float4 prevStaticOffset;
    float4 cameraPos;
    float4 sunDir;          // xyz towards the sun, w night factor
    float4 sunColor;        // rgb, w overcast
    float4 ambientSky;
    float4 ambientGround;
    float4 fogColor;        // rgb, w density per metre
    float2 viewport;
    float2 invViewport;
    float2 hizSize;
    uint hizMips;
    uint flags;
    float projScale;
    float lodErrorPixels;
    float lodBasePixels;
    float time;
    float prevTime;
    float windStrength;
    float exposure;
    float pad0;
    uint instanceCount;
    uint staticInstanceCount;
    uint maxCandidates;
    uint maxRetest;
    uint3 maxDraws;
    uint pad1;
    uint4 binBase0;         // first draw slot of (pass 0, bins 0..2), then (pass 1, bin 0)
    uint4 binBase1;         // (pass 1, bins 1..2), unused
    uint staticInstancesSrv, movingInstancesSrv, dynamicsSrv, bonesSrv;
    uint modelsSrv, lodsSrv, rangesSrv, clustersSrv;
    uint partsSrv, materialsSrv, drawsSrv, drawsUav;
    uint argsUav, countersUav, candidates0Uav, candidates1Uav;
    uint retestUav, dispatchArgsUav, hizSrv, depthSrv;
    uint effectDrawsSrv;
    uint3 pad3;
};

struct RootConstants { uint c0, c1, c2, c3, c4, c5, c6, c7; };

ConstantBuffer<FrameConstants> gFrame : register(b0);
ConstantBuffer<RootConstants> gRoot : register(b1);
SamplerState gSamplerWrap : register(s0);    // anisotropic, wrap
SamplerState gSamplerClamp : register(s1);   // linear, clamp

uint binBase(uint pass, uint bin) {
    const uint i = pass * BIN_COUNT + bin;
    return i < 4 ? gFrame.binBase0[i] : gFrame.binBase1[i - 4];
}

float3 xformPoint(float4 r0, float4 r1, float4 r2, float3 p) {
    return float3(dot(r0.xyz, p) + r0.w, dot(r1.xyz, p) + r1.w, dot(r2.xyz, p) + r2.w);
}
float3 xformDir(float4 r0, float4 r1, float4 r2, float3 v) {
    return float3(dot(r0.xyz, v), dot(r1.xyz, v), dot(r2.xyz, v));
}
float maxScale(float4 r0, float4 r1, float4 r2) {
    const float3 sx = float3(r0.x, r1.x, r2.x), sy = float3(r0.y, r1.y, r2.y), sz = float3(r0.z, r1.z, r2.z);
    return sqrt(max(dot(sx, sx), max(dot(sy, sy), dot(sz, sz))));
}

// Static map objects first, then this frame's moving instances.
GpuInstance loadInstance(uint index) {
    if (index < gFrame.staticInstanceCount) {
        StructuredBuffer<GpuInstance> statics = ResourceDescriptorHeap[gFrame.staticInstancesSrv];
        return statics[index];
    }
    StructuredBuffer<GpuInstance> moving = ResourceDescriptorHeap[gFrame.movingInstancesSrv];
    return moving[index - gFrame.staticInstanceCount];
}

// Map-space instances are moved into Arma's render space here, not on the CPU, so the static
// instance buffer never has to be rewritten when the camera moves.
float3 instanceOffset(GpuInstance inst, bool previous) {
    if ((inst.flags & INST_STATIC_SPACE) == 0) return float3(0, 0, 0);
    return previous ? gFrame.prevStaticOffset.xyz : gFrame.staticOffset.xyz;
}

bool sphereInFrustum(float3 centre, float radius) {
    for (uint i = 0; i < 6; ++i) {
        if (dot(gFrame.frustum[i].xyz, centre) + gFrame.frustum[i].w < -radius) return false;
    }
    return true;
}

// True when the box around a sphere is behind everything in the depth pyramid. The pyramid keeps
// the farthest depth of each texel's area, so the test is conservative. Works for either depth
// direction and either handedness: only the projected box is used.
bool sphereOccluded(float3 centre, float radius, float4x4 viewProj) {
    const bool reversed = (gFrame.flags & FRAME_REVERSED_Z) != 0;
    float2 lo = float2(1e9, 1e9), hi = float2(-1e9, -1e9);
    float zMin = 1e9, zMax = -1e9;
    for (uint i = 0; i < 8; ++i) {
        const float3 corner = centre + radius * float3((i & 1) ? 1.0 : -1.0, (i & 2) ? 1.0 : -1.0, (i & 4) ? 1.0 : -1.0);
        const float4 clip = mul(float4(corner, 1.0), viewProj);
        if (clip.w <= 1e-4) return false;   // crosses the camera plane: treat as visible
        const float3 ndc = clip.xyz / clip.w;
        lo = min(lo, ndc.xy);
        hi = max(hi, ndc.xy);
        zMin = min(zMin, ndc.z);
        zMax = max(zMax, ndc.z);
    }
    const float2 uvLo = saturate(float2(lo.x, -hi.y) * 0.5 + 0.5);
    const float2 uvHi = saturate(float2(hi.x, -lo.y) * 0.5 + 0.5);
    if (uvLo.x >= uvHi.x || uvLo.y >= uvHi.y) return false;   // off screen: the frustum test decides
    const uint2 hizSize = uint2(gFrame.hizSize);
    // Depth pixel -> level 0 texel (the pyramid starts at half size).
    const uint2 tLo = min(uint2(uvLo * gFrame.viewport) >> 1, hizSize - 1);
    const uint2 tHi = min(uint2(uvHi * gFrame.viewport) >> 1, hizSize - 1);
    const uint2 span = tHi - tLo + 1;
    const uint mip = min(uint(ceil(log2(float(max(span.x, span.y))))), gFrame.hizMips - 1);
    const uint2 mipSize = max(hizSize >> mip, uint2(1, 1));
    const uint2 a = min(tLo >> mip, mipSize - 1), b = min(tHi >> mip, mipSize - 1);
    Texture2D<float> hiz = ResourceDescriptorHeap[gFrame.hizSrv];
    const float d0 = hiz.Load(int3(a.x, a.y, mip)), d1 = hiz.Load(int3(b.x, a.y, mip));
    const float d2 = hiz.Load(int3(a.x, b.y, mip)), d3 = hiz.Load(int3(b.x, b.y, mip));
    if (reversed) return zMax < min(min(d0, d1), min(d2, d3));
    return zMin > max(max(d0, d1), max(d2, d3));
}

uint materialOf(GpuInstance inst, GpuCluster cluster) {
    if (inst.material != RTG_NONE) return inst.material;
    StructuredBuffer<GpuPart> parts = ResourceDescriptorHeap[gFrame.partsSrv];
    const uint m = parts[cluster.part].material;
    return m != RTG_NONE ? m : 0;   // material 0 is the plain fallback
}

// ---------------------------------------------------------------------------------------------
#ifdef RTG_VERTEX

struct VsOut {
    float4 position : SV_Position;
    float4 clip : CLIP_NOW;
    float4 prevClip : CLIP_BEFORE;
    float3 worldPos : WORLD_POS;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv : TEXCOORD0;
    nointerpolation uint material : MATERIAL;
};

float4 fetchAttr(ByteAddressBuffer vb, uint address, uint format) {
    switch (format) {
        case VF_FLOAT1: return float4(vb.Load<float>(address), 0, 0, 1);
        case VF_FLOAT2: return float4(vb.Load<float2>(address), 0, 1);
        case VF_FLOAT3: return float4(vb.Load<float3>(address), 1);
        case VF_FLOAT4: return vb.Load<float4>(address);
        case VF_HALF2: { const uint v = vb.Load(address); return float4(f16tof32(v & 0xFFFF), f16tof32(v >> 16), 0, 1); }
        case VF_HALF4: { const uint2 v = vb.Load2(address); return float4(f16tof32(v.x & 0xFFFF), f16tof32(v.x >> 16), f16tof32(v.y & 0xFFFF), f16tof32(v.y >> 16)); }
        case VF_UNORM8X4: { const uint v = vb.Load(address); return float4(v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, v >> 24) / 255.0; }
        case VF_SNORM8X4: { const int v = int(vb.Load(address)); return max(float4((v << 24) >> 24, (v << 16) >> 24, (v << 8) >> 24, v >> 24) / 127.0, -1.0); }
        case VF_UINT8X4: { const uint v = vb.Load(address); return float4(v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, v >> 24); }
        case VF_SNORM16X2: { const int v = int(vb.Load(address)); return float4(max(float2((v << 16) >> 16, v >> 16) / 32767.0, -1.0), 0, 1); }
        case VF_SNORM16X4: { const int2 v = int2(vb.Load2(address)); return max(float4((v.x << 16) >> 16, v.x >> 16, (v.y << 16) >> 16, v.y >> 16) / 32767.0, -1.0); }
        case VF_UNORM16X2: { const uint v = vb.Load(address); return float4(float2(v & 0xFFFF, v >> 16) / 65535.0, 0, 1); }
        case VF_UNORM16X4: { const uint2 v = vb.Load2(address); return float4(v.x & 0xFFFF, v.x >> 16, v.y & 0xFFFF, v.y >> 16) / 65535.0; }
        case VF_UINT16X4: { const uint2 v = vb.Load2(address); return float4(v.x & 0xFFFF, v.x >> 16, v.y & 0xFFFF, v.y >> 16); }
        case VF_UNORM10_2: { const uint v = vb.Load(address); return float4(float3(v & 0x3FF, (v >> 10) & 0x3FF, (v >> 20) & 0x3FF) / 1023.0, (v >> 30) / 3.0); }
        case VF_SINT16X2: { const int v = int(vb.Load(address)); return float4((v << 16) >> 16, v >> 16, 0, 1); }
        default: return float4(0, 0, 0, 1);
    }
}

bool isUnorm(uint format) {
    return format == VF_UNORM8X4 || format == VF_UNORM16X2 || format == VF_UNORM16X4 || format == VF_UNORM10_2;
}

// Normals and tangents stored as unsigned values are taken to be packed over the whole range:
// v * 2 - 1 for normalised formats, v * 2 / 255 - 1 for plain bytes.
float4 unpackVector(float4 raw, uint format) {
    if (isUnorm(format)) return raw * 2.0 - 1.0;
    if (format == VF_UINT8X4) return raw * (2.0 / 255.0) - 1.0;
    return raw;
}
float3 fetchVector(ByteAddressBuffer vb, uint address, uint format) {
    return unpackVector(fetchAttr(vb, address, format), format).xyz;
}

// Blends up to four bone transforms. 'previous' reads last frame's bones for motion vectors.
void skin(GpuDynamic dyn, bool previous, uint4 indices, float4 weights, inout float3 p, inout float3 n, inout float3 t) {
    StructuredBuffer<GpuBone> bones = ResourceDescriptorHeap[gFrame.bonesSrv];
    const uint base = previous ? dyn.prevBoneOffset : dyn.boneOffset;
    float3 sp = 0, sn = 0, st = 0;
    for (uint i = 0; i < 4; ++i) {
        if (weights[i] <= 0) continue;
        const GpuBone b = bones[base + min(indices[i], dyn.boneCount - 1)];
        sp += weights[i] * xformPoint(b.r0, b.r1, b.r2, p);
        sn += weights[i] * xformDir(b.r0, b.r1, b.r2, n);
        st += weights[i] * xformDir(b.r0, b.r1, b.r2, t);
    }
    p = sp; n = sn; t = st;
}

// Foliage sway. An approximation of Arma's wind animation: higher parts of the model move more,
// phase varies with position so neighbouring trees do not move together. To be tuned against captures.
float3 windOffset(float3 worldPos, float heightInModel, float time) {
    const float phase = dot(worldPos.xz, float2(0.37, 0.23));
    const float sway = sin(time * 1.7 + phase) + 0.5 * sin(time * 3.1 + phase * 1.9);
    const float amount = gFrame.windStrength * 0.012 * max(heightInModel, 0.0);
    return float3(sway * amount, 0, 0.6 * sway * amount);
}

VsOut worldVertex(uint vertexId) {
    StructuredBuffer<GpuDraw> draws = ResourceDescriptorHeap[gRoot.c1];
    StructuredBuffer<GpuCluster> clusters = ResourceDescriptorHeap[gFrame.clustersSrv];
    StructuredBuffer<GpuPart> parts = ResourceDescriptorHeap[gFrame.partsSrv];
    StructuredBuffer<GpuMaterial> materials = ResourceDescriptorHeap[gFrame.materialsSrv];
    const GpuDraw draw = draws[gRoot.c0];
    const GpuInstance inst = loadInstance(draw.instance);
    const GpuCluster cluster = clusters[draw.cluster];
    const GpuPart part = parts[cluster.part];
    ByteAddressBuffer vb = ResourceDescriptorHeap[part.vbSrv];
    const uint address = part.vertexOffset + vertexId * part.stride;

    float3 p = fetchAttr(vb, address + part.position.x, part.position.y).xyz;
    float3 n = part.normal.y != VF_NONE ? fetchVector(vb, address + part.normal.x, part.normal.y) : float3(0, 1, 0);
    float4 tangent = float4(1, 0, 0, 1);
    if (part.tangent.y != VF_NONE) {
        const float4 raw = fetchAttr(vb, address + part.tangent.x, part.tangent.y);
        tangent = unpackVector(raw, part.tangent.y);
    }
    float3 t = tangent.xyz;
    float3 prevP = p, prevN = n, prevT = t;

    float4 w0 = inst.r0, w1 = inst.r1, w2 = inst.r2;
    float4 q0 = w0, q1 = w1, q2 = w2;   // last frame's transform
    if (inst.dyn != RTG_NONE) {
        StructuredBuffer<GpuDynamic> dynamics = ResourceDescriptorHeap[gFrame.dynamicsSrv];
        const GpuDynamic dyn = dynamics[inst.dyn];
        q0 = dyn.p0; q1 = dyn.p1; q2 = dyn.p2;
        if ((inst.flags & INST_SKINNED) != 0 && part.boneIndices.y != VF_NONE && dyn.boneCount > 0) {
            const float4 rawIndices = fetchAttr(vb, address + part.boneIndices.x, part.boneIndices.y);
            const uint4 indices = uint4(isUnorm(part.boneIndices.y) ? rawIndices * 255.0 + 0.5 : rawIndices);
            float4 weights = part.boneWeights.y != VF_NONE ? fetchAttr(vb, address + part.boneWeights.x, part.boneWeights.y) : float4(1, 0, 0, 0);
            weights /= max(dot(weights, 1.0), 1e-5);
            skin(dyn, false, indices, weights, p, n, t);
            skin(dyn, true, indices, weights, prevP, prevN, prevT);
        }
    }

    float3 worldPos = xformPoint(w0, w1, w2, p) + instanceOffset(inst, false);
    float3 prevWorld = xformPoint(q0, q1, q2, prevP) + instanceOffset(inst, true);
    const uint materialIndex = materialOf(inst, cluster);
    if (materials[materialIndex].family == FAMILY_FOLIAGE) {
        worldPos += windOffset(worldPos - gFrame.staticOffset.xyz, p.y, gFrame.time);
        prevWorld += windOffset(prevWorld - gFrame.prevStaticOffset.xyz, prevP.y, gFrame.prevTime);
    }

    VsOut o;
    o.clip = mul(float4(worldPos, 1.0), gFrame.viewProj);
    o.position = o.clip;
    o.prevClip = mul(float4(prevWorld, 1.0), gFrame.prevViewProj);
    o.worldPos = worldPos;
    o.normal = xformDir(w0, w1, w2, n);
    o.tangent = float4(xformDir(w0, w1, w2, t), tangent.w);
    o.uv = float2(0, 0);
    if (part.uv.y != VF_NONE) {
        const float3 st = float3(fetchAttr(vb, address + part.uv.x, part.uv.y).xy, 1.0);
        if ((part.flags & PART_UV_ROWS) != 0) o.uv = float2(dot(st, part.uvRow0.xyw), dot(st, part.uvRow1.xyw));
        else if (part.uv.y != VF_SINT16X2) o.uv = st.xy;   // whole-number coordinates mean nothing without their rows
    }
    o.material = materialIndex;
    return o;
}

#endif  // RTG_VERTEX

// ---------------------------------------------------------------------------------------------
#ifdef RTG_PIXEL

struct PsIn {
    float4 position : SV_Position;
    float4 clip : CLIP_NOW;
    float4 prevClip : CLIP_BEFORE;
    float3 worldPos : WORLD_POS;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv : TEXCOORD0;
    nointerpolation uint material : MATERIAL;
    bool frontFace : SV_IsFrontFace;
};

struct PsOut {
    float4 color : SV_Target0;
    float2 motion : SV_Target1;   // screen UV now minus screen UV last frame (for TAA in stage 2)
};

float3 gammaToLinear(float3 c) { return pow(max(c, 0.0), 2.2); }

// Scene light to display values. Arma's tone curve and eye adaptation are not known yet; this is a
// plain exposure curve to be fitted to captures (package 6 test).
float3 toDisplay(float3 linearColor) {
    const float3 mapped = 1.0 - exp(-linearColor * gFrame.exposure);
    return (gFrame.flags & FRAME_ENCODE_GAMMA) != 0 ? pow(mapped, 1.0 / 2.2) : mapped;
}

float3 applyFog(float3 color, float3 worldPos) {
    const float distance = length(worldPos - gFrame.cameraPos.xyz);
    const float fog = 1.0 - exp(-distance * gFrame.fogColor.w);
    return lerp(color, gFrame.fogColor.rgb, fog);
}

float2 motionVector(PsIn i) {
    const float2 now = i.clip.xy / i.clip.w, before = i.prevClip.xy / max(i.prevClip.w, 1e-5);
    return (now - before) * float2(0.5, -0.5);
}

float4 sampleTexture(uint index, float2 uv, float4 fallback) {
    if (index == RTG_NONE) return fallback;
    Texture2D<float4> t = ResourceDescriptorHeap[index];
    return t.Sample(gSamplerWrap, uv);
}

float3 surfaceNormal(PsIn i, GpuMaterial m) {
    float3 n = normalize(i.normal);
    if (!i.frontFace) n = -n;
    if (m.normal == RTG_NONE) return n;
    const float4 s = sampleTexture(m.normal, i.uv, float4(0.5, 0.5, 1, 0.5));
    float2 xy = ((m.flags & MAT_NORMAL_IN_AG) != 0 ? s.ag : s.rg) * 2.0 - 1.0;
    const float3 tn = float3(xy, sqrt(saturate(1.0 - dot(xy, xy))));
    const float3 t = normalize(i.tangent.xyz - n * dot(n, i.tangent.xyz));
    const float3 b = cross(n, t) * (i.tangent.w < 0 ? -1.0 : 1.0);
    return normalize(t * tn.x + b * tn.y + n * tn.z);
}

// One lighting model for every family, with small per-family changes. It follows the shape of
// Arma's lighting (sun + two-colour ambient + specular highlight + fog) but every weight in it is
// an approximation until it has been fitted against captures.
float4 shadeWorld(PsIn i, out float alpha) {
    StructuredBuffer<GpuMaterial> materials = ResourceDescriptorHeap[gFrame.materialsSrv];
    const GpuMaterial m = materials[i.material];
    const float4 albedoSample = sampleTexture(m.albedo, i.uv, float4(1, 1, 1, 1));
    float3 albedo = gammaToLinear(albedoSample.rgb) * m.baseColor.rgb;
    alpha = albedoSample.a * m.baseColor.a;

    const float3 n = surfaceNormal(i, m);
    const float3 l = gFrame.sunDir.xyz;
    const float3 v = normalize(gFrame.cameraPos.xyz - i.worldPos);
    float nl = saturate(dot(n, l));
    float occlusion = 1.0;
    float3 specColor = m.specColor.rgb;
    float specPower = max(m.specColor.a, 1.0);

    if (m.specular != RTG_NONE) {
        // Taken as: green = highlight strength, blue = gloss. To be confirmed from captures.
        const float4 s = sampleTexture(m.specular, i.uv, float4(1, 1, 1, 1));
        specColor *= s.g;
        specPower *= max(s.b, 0.05);
    }
    if (m.family == FAMILY_LAYERED_BUILDING || m.family == FAMILY_TERRAIN) {
        // extra0: large-scale colour or shadow layer multiplied over the surface; extra1: close-up detail.
        if (m.extra0 != RTG_NONE) albedo *= gammaToLinear(sampleTexture(m.extra0, i.uv, float4(1, 1, 1, 1)).rgb) * 2.0;
        if (m.extra1 != RTG_NONE) albedo *= sampleTexture(m.extra1, i.uv * 8.0, float4(0.5, 0.5, 0.5, 1)).rgb * 2.0;
    } else if (m.extra0 != RTG_NONE) {
        occlusion = sampleTexture(m.extra0, i.uv, float4(1, 1, 1, 1)).g;   // ambient shadow
    }
    if (m.family == FAMILY_SKIN) nl = saturate(dot(n, l) * 0.75 + 0.25);          // softer shadow edge on skin
    if (m.family == FAMILY_FOLIAGE) nl = saturate(abs(dot(n, l)) * 0.6 + 0.4);    // leaves let light through
    if (m.family == FAMILY_TERRAIN) specColor *= 0.25;

    const float3 ambient = lerp(gFrame.ambientGround.rgb, gFrame.ambientSky.rgb, n.y * 0.5 + 0.5) * occlusion;
    const float3 h = normalize(l + v);
    const float highlight = pow(saturate(dot(n, h)), specPower) * (specPower + 8.0) / 25.0 * nl;
    float3 color = albedo * (ambient + gFrame.sunColor.rgb * nl) + specColor * gFrame.sunColor.rgb * highlight;
    if (m.family == FAMILY_GLASS) {
        const float fresnel = pow(1.0 - saturate(dot(n, v)), 5.0);
        color += gFrame.ambientSky.rgb * fresnel;
        alpha = saturate(alpha + fresnel * 0.5);
    }
    color = applyFog(color, i.worldPos);
    return float4(toDisplay(color), alpha);
}

#endif  // RTG_PIXEL

#endif  // RTG_COMMON_HLSLI
