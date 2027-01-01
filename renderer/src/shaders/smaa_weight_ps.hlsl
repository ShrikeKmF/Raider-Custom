// SMAA pass 2: how much each edge pixel blends with its neighbour, from the pattern the edges form.
#include "smaa.hlsli"

float4 main(SmaaVsOut i) : SV_Target0 {
    Texture2D edges = ResourceDescriptorHeap[gSmaa.edgesSrv];
    Texture2D area = ResourceDescriptorHeap[gSmaa.areaSrv];
    Texture2D search = ResourceDescriptorHeap[gSmaa.searchSrv];
    float2 pixcoord;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(i.uv, pixcoord, offset);
    return SMAABlendingWeightCalculationPS(i.uv, pixcoord, offset, edges, area, search, float4(0, 0, 0, 0));
}
