// Blended surfaces (glass): same shading, alpha kept for the blend. Motion is not written.
#define RTG_PIXEL
#include "common.hlsli"

PsOut main(PsIn i) {
    float alpha;
    PsOut o;
    o.color = shadeWorld(i, alpha);
    o.color.a = alpha;
    o.motion = float2(0, 0);
    return o;
}
