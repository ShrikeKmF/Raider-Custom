// Sizes of the texture formats we can store. Numbers are DXGI_FORMAT values; no Windows headers needed.
#pragma once
#include <cstdint>

namespace rtg::assets {

struct FormatSize {
    uint32_t blockDim = 0;        // 1 for plain formats, 4 for block-compressed (BC) ones; 0 = not storable
    uint32_t bytesPerBlock = 0;
};

inline FormatSize formatSize(uint32_t f) {
    if (f >= 70 && f <= 72) return {4, 8};     // BC1
    if (f >= 73 && f <= 78) return {4, 16};    // BC2, BC3
    if (f >= 79 && f <= 81) return {4, 8};     // BC4
    if (f >= 82 && f <= 84) return {4, 16};    // BC5
    if (f >= 94 && f <= 99) return {4, 16};    // BC6H, BC7
    if (f >= 1 && f <= 4) return {1, 16};      // R32G32B32A32
    if (f >= 9 && f <= 14) return {1, 8};      // R16G16B16A16
    if (f >= 15 && f <= 18) return {1, 8};     // R32G32
    if (f >= 23 && f <= 32) return {1, 4};     // R10G10B10A2, R11G11B10, R8G8B8A8
    if (f >= 33 && f <= 43) return {1, 4};     // R16G16, R32
    if (f >= 48 && f <= 59) return {1, 2};     // R8G8, R16
    if (f >= 60 && f <= 65) return {1, 1};     // R8, A8
    if (f == 85 || f == 86 || f == 115) return {1, 2};   // B5G6R5, B5G5R5A1, B4G4R4A4
    if (f >= 87 && f <= 93) return {1, 4};     // B8G8R8A8, B8G8R8X8
    return {};
}

// Tightly packed size of one mip level.
inline void mipLayout(const FormatSize& fs, uint32_t width, uint32_t height, uint32_t mip, uint32_t& rowBytes, uint32_t& rows) {
    const uint32_t w = (width >> mip) ? (width >> mip) : 1;
    const uint32_t h = (height >> mip) ? (height >> mip) : 1;
    rowBytes = ((w + fs.blockDim - 1) / fs.blockDim) * fs.bytesPerBlock;
    rows = (h + fs.blockDim - 1) / fs.blockDim;
}

}  // namespace rtg::assets
