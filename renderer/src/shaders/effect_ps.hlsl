// Captured particle and decal draws (package 9 framework). Lit by ambient plus a share of the sun,
// which is roughly how smoke and dust read in Arma; to be fitted against captures before any
// effect is switched over. The blend state decides alpha or additive; colour is premultiplied here.
#define RTG_PIXEL
#include "common.hlsli"

PsOut main(PsIn i) {
    StructuredBuffer<GpuMaterial> materials = ResourceDescriptorHeap[gFrame.materialsSrv];
    const GpuMaterial m = materials[i.material];
    const float4 s = sampleTexture(m.albedo, i.uv, float4(1, 1, 1, 1)) * m.baseColor;
    const float3 light = gFrame.ambientSky.rgb + gFrame.sunColor.rgb * 0.5;
    float3 color = gammaToLinear(s.rgb);
    color = m.family == FAMILY_EFFECT_ADDITIVE ? color : applyFog(color * light, i.worldPos);
    PsOut o;
    o.color = float4(toDisplay(color) * s.a, s.a);
    o.motion = float2(0, 0);
    return o;
}
