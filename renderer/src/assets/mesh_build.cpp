#include "assets/mesh_build.h"
#include "probe/shader_table.h"
#include "core/log.h"
#include <meshoptimizer.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rtg::assets {
namespace {

constexpr uint32_t kFormatFloat3 = 6;    // DXGI_FORMAT_R32G32B32_FLOAT
constexpr uint32_t kFormatFloat4 = 2;    // DXGI_FORMAT_R32G32B32A32_FLOAT
constexpr size_t kMeshletVertices = 64;
constexpr size_t kMeshletTriangles = 124;
constexpr uint32_t kMinTrianglesForLods = 128;   // below this a lower LOD saves nothing worth storing
constexpr uint32_t kMaxGeneratedLods = 5;

const float* positions(const MeshData& m, const PositionLayout& layout) {
    return reinterpret_cast<const float*>(m.vertices.data() + layout.offset);
}

size_t vertexCount(const MeshData& m) {
    return m.vertexStride ? m.vertices.size() / m.vertexStride : 0;
}

// A wrong table entry would feed garbage to the simplifier; plain float positions of a model are
// finite and within a few kilometres of its origin.
bool positionsPlausible(const MeshData& m, const PositionLayout& layout) {
    const size_t count = vertexCount(m);
    if (count == 0) return false;
    for (size_t i = 0; i < count; ++i) {
        float p[3];
        std::memcpy(p, m.vertices.data() + i * m.vertexStride + layout.offset, sizeof(p));
        for (float c : p) {
            if (!std::isfinite(c) || std::fabs(c) > 10000.0f) return false;
        }
    }
    return true;
}

}  // namespace

PositionLayout positionLayoutFor(ShaderKey vs, uint32_t vertexStride) {
    PositionLayout out;
    if (vs == 0) return out;
    const ShaderInfo* info = shaderTable().find(vs);
    if (!info) return out;
    for (const auto& input : info->inputs) {
        if (input.first != "position") continue;
        const ShaderInputField& f = input.second;
        const bool floats = f.format == kFormatFloat3 || f.format == kFormatFloat4;
        // Offset and stride must keep the floats aligned: the simplifier reads them in place.
        if (floats && f.slot == 0 && f.offset + 12 <= vertexStride && f.offset % 4 == 0 && vertexStride % 4 == 0) {
            out.valid = true;
            out.offset = f.offset;
        }
        break;
    }
    return out;
}

void computeBounds(MeshData& m, const PositionLayout& layout) {
    const size_t count = vertexCount(m);
    if (!layout.valid || count == 0 || !positionsPlausible(m, layout)) return;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < count; ++i) {
        float p[3];
        std::memcpy(p, m.vertices.data() + i * m.vertexStride + layout.offset, sizeof(p));
        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], p[a]); hi[a] = std::max(hi[a], p[a]); }
    }
    for (int a = 0; a < 3; ++a) m.boundsCenter[a] = 0.5f * (lo[a] + hi[a]);
    float radiusSq = 0;
    for (size_t i = 0; i < count; ++i) {
        float p[3];
        std::memcpy(p, m.vertices.data() + i * m.vertexStride + layout.offset, sizeof(p));
        float d = 0;
        for (int a = 0; a < 3; ++a) d += (p[a] - m.boundsCenter[a]) * (p[a] - m.boundsCenter[a]);
        radiusSq = std::max(radiusSq, d);
    }
    m.boundsRadius = std::sqrt(radiusSq);
}

uint32_t generateLods(MeshData& m, const PositionLayout& layout) {
    if (!layout.valid || m.lods.empty() || !positionsPlausible(m, layout)) return 0;
    const MeshLod base = m.lods[0];
    if (base.indexCount % 3 != 0 || base.indexCount / 3 < kMinTrianglesForLods) return 0;
    const size_t count = vertexCount(m);
    const float scale = meshopt_simplifyScale(positions(m, layout), count, m.vertexStride);   // error is relative to this
    // The source is copied out because m.indices grows as levels are appended.
    const std::vector<uint32_t> source(m.indices.begin() + base.firstIndex, m.indices.begin() + base.firstIndex + base.indexCount);
    std::vector<uint32_t> scratch(source.size());
    uint32_t added = 0;
    size_t previousCount = source.size();
    for (uint32_t level = 1; level <= kMaxGeneratedLods; ++level) {
        const size_t target = ((source.size() / 3) >> level) * 3;
        if (target < 36) break;
        float error = 0;
        // Always simplified from LOD 0, so errors do not pile up from level to level.
        const size_t got = meshopt_simplify(scratch.data(), source.data(), source.size(), positions(m, layout), count,
                                            m.vertexStride, target, 0.05f * static_cast<float>(level), 0, &error);
        // The simplifier stops early at the error limit; a level that barely differs is not worth keeping.
        if (got == 0 || got > previousCount * 9 / 10) break;
        MeshLod lod;
        lod.firstIndex = static_cast<uint32_t>(m.indices.size());
        lod.indexCount = static_cast<uint32_t>(got);
        lod.error = error * scale;   // metres
        m.indices.insert(m.indices.end(), scratch.begin(), scratch.begin() + static_cast<ptrdiff_t>(got));
        m.lods.push_back(lod);
        previousCount = got;
        ++added;
    }
    return added;
}

uint32_t buildMeshlets(MeshData& m, const PositionLayout& layout) {
    m.clusterOffsets.clear();
    if (m.lods.empty() || m.lods[0].indexCount < 3 || m.lods[0].indexCount % 3 != 0) return 0;
    const MeshLod base = m.lods[0];
    const uint32_t* indices = m.indices.data() + base.firstIndex;
    const size_t count = vertexCount(m);
    const size_t maxMeshlets = meshopt_buildMeshletsBound(base.indexCount, kMeshletVertices, kMeshletTriangles);
    std::vector<meshopt_Meshlet> meshlets(maxMeshlets);
    std::vector<unsigned int> meshletVertices(maxMeshlets * kMeshletVertices);
    std::vector<unsigned char> meshletTriangles(maxMeshlets * kMeshletTriangles * 3);
    size_t built;
    if (layout.valid && positionsPlausible(m, layout)) {
        built = meshopt_buildMeshlets(meshlets.data(), meshletVertices.data(), meshletTriangles.data(), indices, base.indexCount,
                                      positions(m, layout), count, m.vertexStride, kMeshletVertices, kMeshletTriangles, 0.0f);
    } else {
        // Without positions the clusters follow index order: still valid for drawing, looser for culling.
        built = meshopt_buildMeshletsScan(meshlets.data(), meshletVertices.data(), meshletTriangles.data(), indices, base.indexCount,
                                          count, kMeshletVertices, kMeshletTriangles);
    }
    if (built == 0) return 0;
    const meshopt_Meshlet& last = meshlets[built - 1];
    const size_t vertexEntries = last.vertex_offset + last.vertex_count;
    const size_t triangleBytes = last.triangle_offset + static_cast<size_t>(last.triangle_count) * 3;
    // Layout documented in asset_cache.h (MeshData::clusterOffsets).
    std::vector<uint32_t>& out = m.clusterOffsets;
    out.reserve(3 + built * 4 + vertexEntries + (triangleBytes + 3) / 4);
    out.push_back(static_cast<uint32_t>(built));
    out.push_back(static_cast<uint32_t>(vertexEntries));
    out.push_back(static_cast<uint32_t>(triangleBytes));
    for (size_t i = 0; i < built; ++i) {
        out.push_back(meshlets[i].vertex_offset);
        out.push_back(meshlets[i].triangle_offset);
        out.push_back(meshlets[i].vertex_count);
        out.push_back(meshlets[i].triangle_count);
    }
    out.insert(out.end(), meshletVertices.begin(), meshletVertices.begin() + static_cast<ptrdiff_t>(vertexEntries));
    const size_t triangleWords = (triangleBytes + 3) / 4;
    const size_t firstWord = out.size();
    out.resize(firstWord + triangleWords, 0);
    std::memcpy(out.data() + firstWord, meshletTriangles.data(), triangleBytes);
    return static_cast<uint32_t>(built);
}

}  // namespace rtg::assets
