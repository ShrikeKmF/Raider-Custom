// Depth pyramid for occlusion culling: each texel keeps the farthest depth of the area under it.
// Run once per level. Root constants: c0 source view, c1 destination view, c2 c3 source size,
// c4 c5 destination size. An odd source size gives the last texel one more row or column, so
// nothing is left out.
#include "common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 srcSize = uint2(gRoot.c2, gRoot.c3), dstSize = uint2(gRoot.c4, gRoot.c5);
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    Texture2D<float> src = ResourceDescriptorHeap[gRoot.c0];
    RWTexture2D<float> dst = ResourceDescriptorHeap[gRoot.c1];
    const bool reversed = (gFrame.flags & FRAME_REVERSED_Z) != 0;
    const uint2 base = id.xy * 2;
    const uint nx = (id.x == dstSize.x - 1 && (srcSize.x & 1) != 0) ? 3 : 2;
    const uint ny = (id.y == dstSize.y - 1 && (srcSize.y & 1) != 0) ? 3 : 2;
    float farthest = reversed ? 1.0 : 0.0;
    for (uint y = 0; y < ny; ++y) {
        for (uint x = 0; x < nx; ++x) {
            const uint2 p = min(base + uint2(x, y), srcSize - 1);
            const float d = src.Load(int3(p, 0));
            farthest = reversed ? min(farthest, d) : max(farthest, d);
        }
    }
    dst[id.xy] = farthest;
}
