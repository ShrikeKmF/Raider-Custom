// Worker-side processing of a captured mesh: bounds, detail levels and meshlets.
#pragma once
#include "assets/asset_cache.h"

namespace rtg::assets {

// Where float3 positions sit in a vertex, when shader_table.json knows it. valid=false means the
// vertex format is still opaque to us: no bounds, no generated LODs, meshlets by index order only.
struct PositionLayout {
    bool valid = false;
    uint32_t offset = 0;
};
// Looks up the "position" input of a vertex shader in the shader table (float3 or float4, slot 0).
PositionLayout positionLayoutFor(ShaderKey vs, uint32_t vertexStride);

// Fills boundsCenter / boundsRadius. Needs a valid layout.
void computeBounds(MeshData& m, const PositionLayout& layout);
// Appends simplified index ranges after LOD 0 (meshopt_simplify at 1/2, 1/4, ... of the triangles).
// Returns how many levels were added. Needs a valid layout and a triangle list in m.indices / m.lods[0].
uint32_t generateLods(MeshData& m, const PositionLayout& layout);
// Builds meshlets (64 vertices, 124 triangles) for LOD 0 into m.clusterOffsets. Returns the meshlet count.
uint32_t buildMeshlets(MeshData& m, const PositionLayout& layout);

}  // namespace rtg::assets
