// Lookups for the small ids stored in DrawRecord (inputLayoutId, blendId, depthId, rasterId).
// Ids are dense, start at 1, and name a description: two objects with the same description share an id.
// They are valid for the session only; do not write them to a cache file.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace rtg {

struct InputElement {
    std::string semantic;
    uint32_t semanticIndex = 0;
    uint32_t format = 0;        // DXGI_FORMAT
    uint32_t slot = 0;          // vertex buffer slot
    uint32_t offset = 0;        // resolved; never D3D11_APPEND_ALIGNED_ELEMENT
    bool perInstance = false;
    uint32_t stepRate = 0;
};
bool inputLayout(uint32_t id, std::vector<InputElement>& out);

// Copies the D3D11_BLEND_DESC / D3D11_DEPTH_STENCIL_DESC / D3D11_RASTERIZER_DESC the id stands for.
// False if the id is unknown or outSize is not that struct's size.
bool stateDesc(uint32_t id, void* out, size_t outSize);

}  // namespace rtg
