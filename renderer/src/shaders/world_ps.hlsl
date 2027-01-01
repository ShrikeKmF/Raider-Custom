// Opaque materials: plain fallback, normal_specular, layered_building, skin, terrain.
#define RTG_PIXEL
#include "common.hlsli"

PsOut main(PsIn i) {
    float alpha;
    PsOut o;
    o.color = float4(shadeWorld(i, alpha).rgb, 1.0);
    o.motion = motionVector(i);
    return o;
}
