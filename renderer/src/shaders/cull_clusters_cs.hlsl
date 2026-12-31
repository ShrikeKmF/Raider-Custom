// GPU culling, cluster stage (package 7). Root constant c0 = pass.
// Tests each (instance, cluster) pair and writes the survivors, packed, into the indirect
// argument buffer of their material's bin. Pass 0 sends what last frame's depth hides to pass 1.
#include "common.hlsli"

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint pass = gRoot.c0;
    RWStructuredBuffer<uint> counters = ResourceDescriptorHeap[gFrame.countersUav];
    RWStructuredBuffer<uint2> candidates = ResourceDescriptorHeap[pass == 0 ? gFrame.candidates0Uav : gFrame.candidates1Uav];
    const uint count = min(counters[pass == 0 ? COUNTER_CANDIDATES0 : COUNTER_CANDIDATES1], gFrame.maxCandidates);
    if (id.x >= count) return;
    const uint2 pair = candidates[id.x];
    const GpuInstance inst = loadInstance(pair.x);
    StructuredBuffer<GpuCluster> clusters = ResourceDescriptorHeap[gFrame.clustersSrv];
    const GpuCluster cluster = clusters[pair.y];

    if ((inst.flags & INST_NO_CULL) == 0 && (inst.flags & INST_SKINNED) == 0 && cluster.sphere.w > 0) {
        const float radius = cluster.sphere.w * maxScale(inst.r0, inst.r1, inst.r2);
        const float3 centre = xformPoint(inst.r0, inst.r1, inst.r2, cluster.sphere.xyz) + instanceOffset(inst, false);
        if (!sphereInFrustum(centre, radius)) return;
        if (pass == 0) {
            if ((gFrame.flags & FRAME_PREV_HIZ_VALID) != 0) {
                float3 before = xformPoint(inst.r0, inst.r1, inst.r2, cluster.sphere.xyz) + instanceOffset(inst, true);
                if (inst.dyn != RTG_NONE) {
                    StructuredBuffer<GpuDynamic> dynamics = ResourceDescriptorHeap[gFrame.dynamicsSrv];
                    const GpuDynamic dyn = dynamics[inst.dyn];
                    before = xformPoint(dyn.p0, dyn.p1, dyn.p2, cluster.sphere.xyz);
                }
                if (sphereOccluded(before, radius, gFrame.prevViewProj)) {
                    RWStructuredBuffer<uint2> retest = ResourceDescriptorHeap[gFrame.candidates1Uav];
                    uint slot;
                    InterlockedAdd(counters[COUNTER_CANDIDATES1], 1, slot);
                    if (slot < gFrame.maxCandidates) retest[slot] = pair;
                    return;
                }
            }
        } else if (sphereOccluded(centre, radius, gFrame.viewProj)) {
            return;
        }
    }

    StructuredBuffer<GpuMaterial> materials = ResourceDescriptorHeap[gFrame.materialsSrv];
    const uint bin = min(materials[materialOf(inst, cluster)].flags & MAT_BIN_MASK, BIN_COUNT - 1);
    uint slot;
    InterlockedAdd(counters[COUNTER_DRAWS + pass * BIN_COUNT + bin], 1, slot);
    if (slot >= gFrame.maxDraws[bin]) return;   // bin full: ExecuteIndirect clamps to the same limit
    const uint drawId = binBase(pass, bin) + slot;
    RWStructuredBuffer<GpuDraw> draws = ResourceDescriptorHeap[gFrame.drawsUav];
    RWStructuredBuffer<GpuDrawArgs> args = ResourceDescriptorHeap[gFrame.argsUav];
    GpuDraw draw;
    draw.instance = pair.x;
    draw.cluster = pair.y;
    draws[drawId] = draw;
    GpuDrawArgs a;
    a.drawId = drawId;
    a.indexCount = cluster.indexCount;
    a.instanceCount = 1;
    a.startIndex = cluster.firstIndex;
    a.baseVertex = 0;
    a.startInstance = 0;
    args[drawId] = a;
}
