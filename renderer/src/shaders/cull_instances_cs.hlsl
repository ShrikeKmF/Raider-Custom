// GPU culling, instance stage (package 7). Root constant c0 = pass.
//   Pass 0: every instance. Frustum test, then last frame's depth pyramid with last frame's
//           camera. What that hides goes on the retest list; the rest sends its clusters on.
//   Pass 1: the retest list, against this frame's pyramid built from what pass 0 drew.
// Also picks the detail level from the size on screen.
#include "common.hlsli"

uint selectLod(GpuModel model, float radius, float scale, float w) {
    StructuredBuffer<GpuLod> lods = ResourceDescriptorHeap[gFrame.lodsSrv];
    const float pixelsPerMetre = gFrame.projScale / max(w, 1e-3);
    const float diameter = 2.0 * radius * pixelsPerMetre;
    uint lod = 0;
    for (uint i = 1; i < model.lodCount; ++i) {
        const float error = lods[model.firstLod + i].error;
        if (error > 0) {
            // Generated level: usable when its error covers less than the allowed pixels.
            if (error * scale * pixelsPerMetre <= gFrame.lodErrorPixels) lod = i;
        } else if (diameter < gFrame.lodBasePixels / float(1u << min(i - 1, 15u))) {
            // Arma's own level (switch distance unknown): one step for each halving of the size on screen.
            lod = i;
        }
    }
    return lod;
}

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint pass = gRoot.c0;
    RWStructuredBuffer<uint> counters = ResourceDescriptorHeap[gFrame.countersUav];
    RWStructuredBuffer<uint> retest = ResourceDescriptorHeap[gFrame.retestUav];
    uint index = id.x;
    if (pass == 0) {
        if (index >= gFrame.instanceCount) return;
    } else {
        if (index >= min(counters[COUNTER_RETEST], gFrame.maxRetest)) return;
        index = retest[index];
    }
    const GpuInstance inst = loadInstance(index);
    if ((inst.flags & INST_HIDDEN) != 0) return;
    StructuredBuffer<GpuModel> models = ResourceDescriptorHeap[gFrame.modelsSrv];
    const GpuModel model = models[inst.model];
    if (model.lodCount == 0) return;   // geometry not on the GPU yet

    const float scale = maxScale(inst.r0, inst.r1, inst.r2);
    const float radius = model.sphere.w * scale;
    const float3 centre = xformPoint(inst.r0, inst.r1, inst.r2, model.sphere.xyz) + instanceOffset(inst, false);
    const bool cullable = (inst.flags & INST_NO_CULL) == 0 && model.sphere.w > 0;
    if (cullable) {
        if (!sphereInFrustum(centre, radius)) return;
        if (pass == 0) {
            if ((gFrame.flags & FRAME_PREV_HIZ_VALID) != 0) {
                float3 before = xformPoint(inst.r0, inst.r1, inst.r2, model.sphere.xyz) + instanceOffset(inst, true);
                if (inst.dyn != RTG_NONE) {
                    StructuredBuffer<GpuDynamic> dynamics = ResourceDescriptorHeap[gFrame.dynamicsSrv];
                    const GpuDynamic dyn = dynamics[inst.dyn];
                    before = xformPoint(dyn.p0, dyn.p1, dyn.p2, model.sphere.xyz);
                }
                if (sphereOccluded(before, radius, gFrame.prevViewProj)) {
                    uint slot;
                    InterlockedAdd(counters[COUNTER_RETEST], 1, slot);
                    if (slot < gFrame.maxRetest) retest[slot] = index;
                    return;
                }
            }
        } else if (sphereOccluded(centre, radius, gFrame.viewProj)) {
            return;
        }
    }

    const float w = mul(float4(centre, 1.0), gFrame.viewProj).w;
    const uint lod = selectLod(model, radius, scale, w);
    StructuredBuffer<GpuLod> lods = ResourceDescriptorHeap[gFrame.lodsSrv];
    StructuredBuffer<GpuRange> ranges = ResourceDescriptorHeap[gFrame.rangesSrv];
    const GpuLod level = lods[model.firstLod + lod];
    uint total = 0;
    for (uint r = 0; r < level.rangeCount; ++r) total += ranges[level.firstRange + r].clusterCount;
    if (total == 0) return;
    uint unused;
    InterlockedAdd(counters[COUNTER_VISIBLE_INSTANCES], 1, unused);

    // Reserve room for every cluster of the level in one step, then fill it in.
    RWStructuredBuffer<uint2> candidates = ResourceDescriptorHeap[pass == 0 ? gFrame.candidates0Uav : gFrame.candidates1Uav];
    uint base;
    InterlockedAdd(counters[pass == 0 ? COUNTER_CANDIDATES0 : COUNTER_CANDIDATES1], total, base);
    uint written = 0;
    for (uint r2 = 0; r2 < level.rangeCount; ++r2) {
        const GpuRange range = ranges[level.firstRange + r2];
        for (uint c = 0; c < range.clusterCount; ++c, ++written) {
            if (base + written >= gFrame.maxCandidates) return;   // list full: the rest is dropped (counted on the CPU)
            candidates[base + written] = uint2(index, range.firstCluster + c);
        }
    }
}
