#include "render/shader_fields.h"

#include <dxgiformat.h>
#include <cmath>
#include <cstring>

namespace rtg::render {

namespace {
const CbSnapshot* findCb(const DrawRecord& d, const CbField& f) {
    for (const CbSnapshot& cb : d.cbs) {
        if (cb.slot == f.slot && static_cast<int>(cb.stage) == f.stage && cb.data) return &cb;
    }
    return nullptr;
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// The probe writes "float4x4" for both ways round and keeps the layout in its notes. An affine
// matrix tells us itself: the row or the column that reads (0, 0, 0, 1) is the one without the
// translation. With no translation at all both read that way, and the table's convention wins.
bool closeTo(float a, float b) { return std::fabs(a - b) < 1e-4f; }
bool rowVectors(const float* m) { return closeTo(m[3], 0) && closeTo(m[7], 0) && closeTo(m[11], 0) && closeTo(m[15], 1); }
bool columnVectors(const float* m) { return closeTo(m[12], 0) && closeTo(m[13], 0) && closeTo(m[14], 0) && closeTo(m[15], 1); }

uint32_t matrixFloats(const std::string& kind) {
    if (startsWith(kind, "float3x4") || startsWith(kind, "float4x3")) return 12;
    if (startsWith(kind, "float4x4")) return 16;
    return 0;
}
}  // namespace

bool readFloats(const DrawRecord& d, const CbField& f, uint32_t element, uint32_t floatsPerElement, float* out, uint32_t count) {
    const CbSnapshot* cb = findCb(d, f);
    if (!cb) return false;
    const size_t begin = static_cast<size_t>(f.offset) + static_cast<size_t>(element) * floatsPerElement * 4;
    const size_t bytes = static_cast<size_t>(count) * 4;
    if (begin + bytes > cb->data->size()) return false;
    std::memcpy(out, cb->data->data() + begin, bytes);
    return true;
}

bool isMatrixKind(const std::string& kind) { return matrixFloats(kind) != 0; }

bool readMat34(const DrawRecord& d, const CbField& f, uint32_t element, Mat34& out) {
    const uint32_t n = matrixFloats(f.kind);
    if (n == 0 || element >= (f.count ? f.count : 1)) return false;
    float m[16];
    if (!readFloats(d, f, element, n, m, n)) return false;
    if (startsWith(f.kind, "float3x4")) {
        std::memcpy(out.m, m, sizeof(out.m));
    } else if (startsWith(f.kind, "float4x3")) {
        for (int i = 0; i < 3; ++i) {
            out.m[i * 4 + 0] = m[0 * 3 + i];
            out.m[i * 4 + 1] = m[1 * 3 + i];
            out.m[i * 4 + 2] = m[2 * 3 + i];
            out.m[i * 4 + 3] = m[3 * 3 + i];
        }
    } else if (startsWith(f.kind, "float4x4t") || (!rowVectors(m) && columnVectors(m))) {
        std::memcpy(out.m, m, sizeof(out.m));
    } else {
        for (int i = 0; i < 3; ++i) {
            out.m[i * 4 + 0] = m[0 + i];
            out.m[i * 4 + 1] = m[4 + i];
            out.m[i * 4 + 2] = m[8 + i];
            out.m[i * 4 + 3] = m[12 + i];
        }
    }
    for (float v : out.m) {
        if (!std::isfinite(v)) return false;
    }
    return true;
}

bool readVec(const DrawRecord& d, const ShaderInfo* info, const char* name, float* out, uint32_t count) {
    if (!info) return false;
    const CbField* f = info->field(name);
    if (!f || matrixFloats(f->kind) != 0) return false;
    // "float3" may only be read as three floats, and so on; a longer read would take a neighbour.
    const uint32_t have = startsWith(f->kind, "float4") ? 4u : startsWith(f->kind, "float3") ? 3u : startsWith(f->kind, "float2") ? 2u : 1u;
    if (count > have) return false;
    if (!readFloats(d, *f, 0, have, out, count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        if (!std::isfinite(out[i])) return false;
    }
    return true;
}

VertexFormat vertexFormatFromDxgi(uint32_t f) {
    switch (f) {
        case DXGI_FORMAT_R32_FLOAT: return VfFloat1;
        case DXGI_FORMAT_R32G32_FLOAT: return VfFloat2;
        case DXGI_FORMAT_R32G32B32_FLOAT: return VfFloat3;
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return VfFloat4;
        case DXGI_FORMAT_R16G16_FLOAT: return VfHalf2;
        case DXGI_FORMAT_R16G16B16A16_FLOAT: return VfHalf4;
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM: return VfUnorm8x4;
        case DXGI_FORMAT_R8G8B8A8_SNORM: return VfSnorm8x4;
        case DXGI_FORMAT_R8G8B8A8_UINT: return VfUint8x4;
        case DXGI_FORMAT_R16G16_SNORM: return VfSnorm16x2;
        case DXGI_FORMAT_R16G16_SINT: return VfSint16x2;
        case DXGI_FORMAT_R16G16B16A16_SNORM: return VfSnorm16x4;
        case DXGI_FORMAT_R16G16_UNORM: return VfUnorm16x2;
        case DXGI_FORMAT_R16G16B16A16_UNORM: return VfUnorm16x4;
        case DXGI_FORMAT_R16G16B16A16_UINT: case DXGI_FORMAT_R16G16B16A16_SINT: return VfUint16x4;
        case DXGI_FORMAT_R10G10B10A2_UNORM: return VfUnorm10_2;
        default: return VfNone;
    }
}

VertexLayout layoutFor(const ShaderInfo& vs) {
    VertexLayout out;
    for (const auto& [name, in] : vs.inputs) {
        if (in.slot != 0) continue;   // other slots are per-instance streams, not part of the cached mesh
        const GpuAttr attr = {in.offset, static_cast<uint32_t>(vertexFormatFromDxgi(in.format))};
        if (attr.format == VfNone) continue;
        const bool first = in.semanticIndex == 0;
        if (name == "position" || (in.semantic == "POSITION" && first)) out.position = attr;
        else if (name == "normal" || (in.semantic == "NORMAL" && first)) out.normal = attr;
        else if (name == "tangent" || (in.semantic == "TANGENT" && first)) out.tangent = attr;
        else if (name == "uv" || name == "uv0" || (in.semantic == "TEXCOORD" && first)) out.uv = attr;
        else if (name == "uv1" || (in.semantic == "TEXCOORD" && in.semanticIndex == 1)) out.uv1 = attr;
        else if (name == "boneIndices" || (in.semantic == "BLENDINDICES" && first)) out.boneIndices = attr;
        else if (name == "boneWeights" || (in.semantic == "BLENDWEIGHT" && first)) out.boneWeights = attr;
    }
    const uint32_t pf = out.position.format;
    // Packed integer positions would need a scale and offset we do not know, so only float positions count.
    out.valid = pf == VfFloat3 || pf == VfFloat4 || pf == VfHalf4;
    return out;
}

bool instanceStreamOf(const ShaderInfo& vs, InstanceStream& out) {
    for (const auto& [name, in] : vs.inputs) {
        if (name != "instanceWorld") continue;
        // Three float4 rows, one after the other, in a per-instance vertex stream.
        if (in.slot == 0 || in.slot >= 4 || in.format != DXGI_FORMAT_R32G32B32A32_FLOAT) return false;
        out.slot = in.slot;
        out.offset = in.offset;
        return true;
    }
    return false;
}

bool readInstanceRows(const uint8_t* bytes, size_t size, uint32_t stride, const InstanceStream& stream, uint32_t instance, Mat34& out) {
    const size_t begin = static_cast<size_t>(instance) * stride + stream.offset;
    if (!bytes || stride < stream.offset + sizeof(out.m) || begin + sizeof(out.m) > size) return false;
    std::memcpy(out.m, bytes + begin, sizeof(out.m));
    for (float v : out.m) {
        if (!std::isfinite(v)) return false;
    }
    return true;
}

bool readUvRows(const DrawRecord& d, const ShaderInfo& vs, float rows[8]) {
    const CbField* f = vs.field("uvTransform");
    return f && f->count >= 2 && f->kind.rfind("float4", 0) == 0 && !isMatrixKind(f->kind) && readFloats(d, *f, 0, 4, rows, 8);
}

bool readBoneFirst(const DrawRecord& d, const ShaderInfo& vs, uint32_t& first) {
    first = 0;
    const CbField* f = vs.field("boneFirst");
    if (!f) return true;   // the table names no offset: bones start at the first entry
    float v = 0;
    if (!readFloats(d, *f, 0, 1, &v, 1) || !std::isfinite(v) || v < 0) return false;
    // "float/255": the shader is handed n / 255. Plain "float": the index itself.
    if (f->kind == "float/255") v *= 255.0f;
    else if (f->kind != "float") return false;
    if (v > 65535.0f) return false;
    first = static_cast<uint32_t>(v + 0.5f);
    return true;
}

MaterialFamily familyFromName(const std::string& name, bool& known) {
    known = true;
    if (name == "normal_specular") return FamilyNormalSpecular;
    if (name == "layered_building") return FamilyLayeredBuilding;
    if (name == "alpha_cutout_foliage") return FamilyFoliage;
    if (name == "skin") return FamilySkin;
    if (name == "glass") return FamilyGlass;
    if (name == "terrain") return FamilyTerrain;
    if (name == "particle_alpha" || name == "decal") return FamilyEffectAlpha;
    if (name == "particle_additive") return FamilyEffectAdditive;
    if (name == "plain") return FamilyPlain;
    known = false;
    return FamilyPlain;
}

Mat34 mul(const Mat34& a, const Mat34& b) {
    Mat34 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i * 4 + j] = a.m[i * 4 + 0] * b.m[0 * 4 + j] + a.m[i * 4 + 1] * b.m[1 * 4 + j] + a.m[i * 4 + 2] * b.m[2 * 4 + j];
        }
        r.m[i * 4 + 3] += a.m[i * 4 + 3];
    }
    return r;
}

float maxScale(const Mat34& m) {
    float best = 0;
    for (int c = 0; c < 3; ++c) {
        const float s = m.m[c] * m.m[c] + m.m[4 + c] * m.m[4 + c] + m.m[8 + c] * m.m[8 + c];
        if (s > best) best = s;
    }
    return std::sqrt(best);
}

}  // namespace rtg::render
