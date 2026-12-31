// Alpha cut-out materials (foliage): same shading, pixels under the material's alpha reference are dropped.
#define RTG_PIXEL
#include "common.hlsli"

PsOut main(PsIn i) {
    float alpha;
    const float4 shaded = shadeWorld(i, alpha);
    StructuredBuffer<GpuMaterial> materials = ResourceDescriptorHeap[gFrame.materialsSrv];
    clip(alpha - materials[i.material].alphaRef);
    PsOut o;
    o.color = float4(shaded.rgb, 1.0);
    o.motion = motionVector(i);
    return o;
}
