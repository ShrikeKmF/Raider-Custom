// Reading what shader_table.json names: constant-buffer fields of a captured draw, vertex layouts,
// material families. Nothing here knows an Arma layout by itself; it all comes from the table.
#pragma once
#include "render/gpu_types.h"
#include "probe/shader_table.h"

namespace rtg::render {

// Affine transform, three rows of (axis.xyz, translation): p' = M * [p, 1].
struct Mat34 { float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; };

// Copies 'count' floats of element 'element' of a field out of the draw's constant-buffer copy.
// False when the buffer was not captured or is too short.
bool readFloats(const DrawRecord& d, const CbField& f, uint32_t element, uint32_t floatsPerElement, float* out, uint32_t count);

// Matrix kinds understood: float3x4 (as Mat34), float4x3 (rows = X, Y, Z axes, translation),
// float4x4 (row vectors, translation in the last row; read as its transpose when the numbers show
// the translation is in the last column), float4x4t (always the transpose). "[]" marks arrays.
bool isMatrixKind(const std::string& kind);
bool readMat34(const DrawRecord& d, const CbField& f, uint32_t element, Mat34& out);
bool readVec(const DrawRecord& d, const ShaderInfo* info, const char* name, float* out, uint32_t count);

struct VertexLayout {
    GpuAttr position, normal, tangent, uv, boneIndices, boneWeights;
    bool valid = false;      // float position found in vertex buffer slot 0
};
VertexLayout layoutFor(const ShaderInfo& vs);
VertexFormat vertexFormatFromDxgi(uint32_t dxgiFormat);

// "unknown" and names this build does not know both come back as FamilyPlain with known=false.
MaterialFamily familyFromName(const std::string& name, bool& known);

Mat34 mul(const Mat34& a, const Mat34& b);   // a after b
float maxScale(const Mat34& m);

}  // namespace rtg::render
