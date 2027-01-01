// Stage 2.1: SMAA 1x (subpixel morphological anti-aliasing) on the finished colour image.
// The algorithm and its lookup textures are the reference implementation by Jimenez, Echevarria,
// Masia, Navarro and Gutierrez (MIT licence, see third_party/smaa/LICENSE.txt); this file only
// connects it to the renderer's root signature and bindless heap.
#ifndef RTG_SMAA_HLSLI
#define RTG_SMAA_HLSLI

// Root constants (register b1): texture slots in the descriptor heap, and the image size.
struct SmaaRoot {
    uint colorSrv, edgesSrv, weightsSrv, areaSrv, searchSrv;
    float width, height;
    uint pad;
};
ConstantBuffer<SmaaRoot> gSmaa : register(b1);
SamplerState gSmaaLinear : register(s1);   // linear, clamped
SamplerState gSmaaPoint : register(s2);    // point, clamped

#define SMAA_RT_METRICS float4(1.0 / gSmaa.width, 1.0 / gSmaa.height, gSmaa.width, gSmaa.height)
#define SMAA_PRESET_HIGH
#define SMAA_CUSTOM_SL
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(gSmaaLinear, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(gSmaaPoint, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(gSmaaLinear, coord, 0, offset)
#define SMAASample(tex, coord) tex.Sample(gSmaaLinear, coord)
#define SMAASamplePoint(tex, coord) tex.Sample(gSmaaPoint, coord)
#define SMAASampleOffset(tex, coord, offset) tex.Sample(gSmaaLinear, coord, offset)
#define SMAAGather(tex, coord) tex.Gather(gSmaaLinear, coord, 0)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#include "third_party/smaa/SMAA.hlsl"

struct SmaaVsOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

#endif
