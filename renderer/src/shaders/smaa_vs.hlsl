// One triangle over the whole image for the three SMAA passes.
#include "smaa.hlsli"

SmaaVsOut main(uint id : SV_VertexID) {
    SmaaVsOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
