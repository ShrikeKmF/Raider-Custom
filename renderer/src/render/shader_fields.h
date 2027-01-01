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
    GpuAttr position, normal, tangent, uv, uv1, boneIndices, boneWeights;
    bool valid = false;      // float position found in vertex buffer slot 0
};
VertexLayout layoutFor(const ShaderInfo& vs);
VertexFormat vertexFormatFromDxgi(uint32_t dxgiFormat);

// "unknown" and names this build does not know both come back as FamilyPlain with known=false.
MaterialFamily familyFromName(const std::string& name, bool& known);

// --- What the first real table (game 2.22) needed ---
// Per-instance transforms in a vertex stream: the table marks them by naming the stream's first
// input "instanceWorld" (three float4 rows: axes and translation, like float3x4). The rows are in
// the space of the "instanceParent" constant-buffer matrix; the world transform is parent * rows.
struct InstanceStream { uint32_t slot = 0, offset = 0; };
bool instanceStreamOf(const ShaderInfo& vs, InstanceStream& out);
// 'bytes' is the stream as captured for the draw: instance 0 first, 'stride' bytes each.
bool readInstanceRows(const uint8_t* bytes, size_t size, uint32_t stride, const InstanceStream& stream, uint32_t instance, Mat34& out);
// cb "uvTransform" (kind "float4[]", count 2 or more): the two rows that turn a stored texture
// coordinate (s, t) into uv; needed when the coordinate is stored as whole numbers (R16G16_SINT).
bool readUvRows(const DrawRecord& d, const ShaderInfo& vs, float rows[8]);
// cb "boneFirst" (kind "float", or "float/255" when the shader gets n / 255): index of the draw's
// first bone in "bones". No such field = 0. False = named but not readable.
bool readBoneFirst(const DrawRecord& d, const ShaderInfo& vs, uint32_t& first);

Mat34 mul(const Mat34& a, const Mat34& b);   // a after b
float maxScale(const Mat34& m);

}  // namespace rtg::render
