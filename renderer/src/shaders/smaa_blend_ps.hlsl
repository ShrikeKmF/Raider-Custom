// SMAA pass 3: the image blended with its neighbours by the weights of pass 2.
#include "smaa.hlsli"

float4 main(SmaaVsOut i) : SV_Target0 {
    Texture2D color = ResourceDescriptorHeap[gSmaa.colorSrv];
    Texture2D weights = ResourceDescriptorHeap[gSmaa.weightsSrv];
    float4 offset;
    SMAANeighborhoodBlendingVS(i.uv, offset);
    return SMAANeighborhoodBlendingPS(i.uv, offset, color, weights);
}
