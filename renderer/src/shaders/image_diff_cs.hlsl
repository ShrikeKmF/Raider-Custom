// Image difference (packages 3 and 6): per 8x8-pixel tile, the sum and the maximum of the absolute
// colour difference between two images. The CPU adds the tiles up.
// Stands alone on purpose: it runs on the shell's queue and shares nothing with common.hlsli.
Texture2D<float4> ImageA : register(t0);
Texture2D<float4> ImageB : register(t1);
RWStructuredBuffer<float4> Tiles : register(u0);   // x sum of mean RGB difference, y max, z pixels over the limit, w pixels

cbuffer DiffParams : register(b0) {
    uint gWidth;
    uint gHeight;
    uint gTilesX;
    float gLimit;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 base = id.xy * 8;
    if (base.x >= gWidth || base.y >= gHeight) return;
    float sum = 0, largest = 0, over = 0, count = 0;
    for (uint y = 0; y < 8; ++y) {
        for (uint x = 0; x < 8; ++x) {
            const uint2 p = base + uint2(x, y);
            if (p.x >= gWidth || p.y >= gHeight) continue;
            const float3 d = abs(ImageA.Load(int3(p, 0)).rgb - ImageB.Load(int3(p, 0)).rgb);
            const float m = max(d.r, max(d.g, d.b));
            sum += (d.r + d.g + d.b) / 3.0;
            largest = max(largest, m);
            over += m > gLimit ? 1.0 : 0.0;
            count += 1.0;
        }
    }
    Tiles[id.y * gTilesX + id.x] = float4(sum, largest, over, count);
}
