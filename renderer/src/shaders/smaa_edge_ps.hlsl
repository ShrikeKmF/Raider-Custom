// SMAA pass 1: edges from luma differences of the display-referred colour image.
#include "smaa.hlsli"

float2 main(SmaaVsOut i) : SV_Target0 {
    Texture2D color = ResourceDescriptorHeap[gSmaa.colorSrv];
    float4 offset[3];
    SMAAEdgeDetectionVS(i.uv, offset);
    return SMAALumaEdgeDetectionPS(i.uv, offset, color);
}
