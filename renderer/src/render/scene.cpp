#include "render/scene.h"
#include "render/thread_stats.h"
#include "core/config.h"
#include "core/log.h"
#include "world/map_db.h"

#include <dxgiformat.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rtg::render {

namespace {

constexpr uint64_t kVertexPageBytes = 64ull << 20;
constexpr uint64_t kLoadBudgetBytes = 48ull << 20;       // geometry and texture bytes taken in per frame
constexpr uint32_t kStaticBatch = 131072;                // map objects uploaded per frame while the map loads
constexpr uint32_t kChangesPerFrame = 2048;
constexpr uint32_t kModelPollsPerFrame = 256;
constexpr uint32_t kClusterIndices = 124 * 3;            // same size as the asset cache's meshlets
constexpr size_t kCoveredCacheMax = 1u << 20;

float halfToFloat(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, man = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        if (man == 0) {
            bits = sign << 31;
        } else {
            // Subnormal half: renormalise.
            uint32_t e = 113, m = man;
            while ((m & 0x400) == 0) { m <<= 1; --e; }
            bits = (sign << 31) | (e << 23) | ((m & 0x3FF) << 13);
        }
    } else if (exp == 31) {
        bits = (sign << 31) | 0x7F800000u | (man << 13);
    } else {
        bits = (sign << 31) | ((exp + 112) << 23) | (man << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

void decodePosition(const uint8_t* vertex, GpuAttr attr, float out[3]) {
    const uint8_t* p = vertex + attr.offset;
    if (attr.format == VfHalf4) {
        uint16_t h[3];
        std::memcpy(h, p, 6);
        out[0] = halfToFloat(h[0]); out[1] = halfToFloat(h[1]); out[2] = halfToFloat(h[2]);
    } else {
        std::memcpy(out, p, 12);   // VfFloat3 / VfFloat4
    }
}

uint32_t positionBytes(uint32_t format) { return format == VfHalf4 ? 8u : format == VfFloat4 ? 16u : 12u; }

// Sphere around the box of a set of vertices: cheap and tight enough for culling.
void boundIndices(const MeshData& md, GpuAttr pos, const uint32_t* idx, uint32_t count, float sphere[4]) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t i = 0; i < count; ++i) {
        float p[3];
        decodePosition(md.vertices.data() + size_t(idx[i]) * md.vertexStride, pos, p);
        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], p[a]); hi[a] = std::max(hi[a], p[a]); }
    }
    float r2 = 0;
    for (int a = 0; a < 3; ++a) sphere[a] = (lo[a] + hi[a]) * 0.5f;
    for (uint32_t i = 0; i < count; ++i) {
        float p[3];
        decodePosition(md.vertices.data() + size_t(idx[i]) * md.vertexStride, pos, p);
        const float dx = p[0] - sphere[0], dy = p[1] - sphere[1], dz = p[2] - sphere[2];
        r2 = std::max(r2, dx * dx + dy * dy + dz * dz);
    }
    sphere[3] = std::sqrt(r2);
}

DXGI_FORMAT stripSrgb(DXGI_FORMAT f) {
    // Every colour texture is sampled raw and decoded in the shader, so sRGB formats lose the flag.
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_BC1_UNORM_SRGB: return DXGI_FORMAT_BC1_UNORM;
        case DXGI_FORMAT_BC2_UNORM_SRGB: return DXGI_FORMAT_BC2_UNORM;
        case DXGI_FORMAT_BC3_UNORM_SRGB: return DXGI_FORMAT_BC3_UNORM;
        case DXGI_FORMAT_BC7_UNORM_SRGB: return DXGI_FORMAT_BC7_UNORM;
        default: return f;
    }
}

bool worldRole(PassKind k) { return k == PassKind::Opaque || k == PassKind::Terrain || k == PassKind::Vegetation; }

// Map object transform in map space: render axes (east, up, north), metres from the map origin.
// Arma's model space is taken as X right, Y up, Z forward; coveredByStatic() checks that against
// Arma's own draws of the same objects.
void staticWorld(const MapObject& o, float out[12]) {
    const float3 d = o.dirVec, u = o.upVec;
    const float3 s = {d.y * u.z - d.z * u.y, d.z * u.x - d.x * u.z, d.x * u.y - d.y * u.x};   // side = dir x up
    const float k = o.scale;
    const float X[3] = {s.x * k, s.z * k, s.y * k};
    const float Y[3] = {u.x * k, u.z * k, u.y * k};
    const float Z[3] = {d.x * k, d.z * k, d.y * k};
    const float T[3] = {static_cast<float>(o.pos.x), static_cast<float>(o.pos.z), static_cast<float>(o.pos.y)};
    for (int i = 0; i < 3; ++i) {
        out[i * 4 + 0] = X[i];
        out[i * 4 + 1] = Y[i];
        out[i * 4 + 2] = Z[i];
        out[i * 4 + 3] = T[i];
    }
}

}  // namespace

struct Scene::Prepared {
    MeshKey key = 0;
    bool ok = false;
    const char* why = "";
    Buffer upload;                   // vertices, then indices
    uint64_t vertexBytes = 0, indexBytes = 0;
    std::vector<GpuCluster> clusters;   // firstIndex relative to this mesh's indices
    std::vector<LodInfo> lods;          // firstCluster relative to clusters
    float sphere[4] = {};
    VertexLayout layout;
    uint32_t stride = 0;
    uint32_t lod0IndexCount = 0;
};

struct Scene::PreparedTexture {
    TextureKey key = 0;
    bool ok = false;
    ComPtr<D3D12MA::Allocation> texture;
    Buffer upload;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint64_t bytes = 0;
};

void describeTextures(const ShaderInfo* ps, const TextureKey* srvKeys, MaterialDesc& out) {
    if (!ps) return;
    for (const auto& [name, slot] : ps->textures) {
        if (slot >= 16) continue;
        const TextureKey key = srvKeys[slot];
        if (name == "albedo" || name == "diffuse") out.albedo = key;
        else if (name == "normal") out.normal = key;
        else if (name == "normalAG") { out.normal = key; out.normalInAG = true; }
        else if (name == "specular") out.specular = key;
        else if (name == "macro" || name == "mask" || name == "ambientShadow") out.extra0 = key;
        else if (name == "detail" || name == "layer") out.extra1 = key;
    }
}

Scene::Scene() = default;
Scene::~Scene() = default;

bool Scene::init(Gpu& gpu) {
    gpu_ = &gpu;
    loads_ = jobs::newCounter();
    const bool ok =
        models_.init(gpu, sizeof(GpuModel), 4096 * sizeof(GpuModel), false, L"rtg models") &&
        lods_.init(gpu, sizeof(GpuLod), 16384 * sizeof(GpuLod), false, L"rtg lods") &&
        ranges_.init(gpu, sizeof(GpuRange), 32768 * sizeof(GpuRange), false, L"rtg ranges") &&
        clusters_.init(gpu, sizeof(GpuCluster), 65536 * sizeof(GpuCluster), false, L"rtg clusters") &&
        parts_.init(gpu, sizeof(GpuPart), 4096 * sizeof(GpuPart), false, L"rtg parts") &&
        materials_.init(gpu, sizeof(GpuMaterial), 4096 * sizeof(GpuMaterial), false, L"rtg materials") &&
        staticInstances_.init(gpu, sizeof(GpuInstance), 65536 * sizeof(GpuInstance), false, L"rtg static instances") &&
        indices_.init(gpu, 4, 32ull << 20, true, L"rtg index pool", D3D12_RESOURCE_STATE_INDEX_BUFFER);
    if (!ok) return false;

    // 1x1 white: stands in for a texture that is still loading or was never captured.
    D3D12_RESOURCE_DESC td = {};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = td.Height = 1;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (!gpu.createTexture(td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, L"rtg white", whiteTexture_)) return false;
    whiteSrv_ = gpu.allocSlot();
    gpu.device->CreateShaderResourceView(whiteTexture_->GetResource(), nullptr, gpu.slotCpu(whiteSrv_));
    whiteNeedsUpload_ = true;

    // Material 0 is the plain fallback, so index 0 is always safe to use.
    return true;
}

void Scene::shutdown() {
    if (loads_) {
        jobs::wait(loads_);   // load jobs hold a pointer to this object
        jobs::freeCounter(loads_);
        loads_ = nullptr;
    }
    std::lock_guard<std::mutex> lock(mu_);
    finishedMeshes_.clear();
    finishedLand_.reset();
    landFor_.reset();
    landFailedFor_.reset();
    landModels_.clear();
    landBuilding_ = false;
    landPage_.reset();
    landIndexOffset_ = landIndexBytes_ = 0;
    finishedTextures_.clear();
    texturesToCopy_.clear();
    textureHold_.clear();
    whiteTexture_.Reset();
    vertexPages_.clear();
    for (Table* t : {&models_, &lods_, &ranges_, &clusters_, &parts_, &materials_, &staticInstances_, &indices_}) t->shutdown();
    meshes_.clear();
    textures_.clear();
    materialIndex_.clear();
}

// ---------------------------------------------------------------------------------------------
// Loading (job workers)

void Scene::prepareMeshJob(Scene* self, MeshKey key, ShaderKey vs) {
    ScopedThreadTime timed;
    auto out = std::make_unique<Prepared>();
    out->key = key;
    do {
        const ShaderInfo* vsInfo = shaderTable().find(vs);
        if (!vsInfo) { out->why = "vertex shader not in the table"; break; }
        out->layout = layoutFor(*vsInfo);
        if (!out->layout.valid) { out->why = "no float position input in the table"; break; }
        const MeshData* md = assetCache().mesh(key);   // may read the disk; that is why this is a job
        if (!md || md->vertexStride == 0 || md->vertices.empty() || md->indices.empty()) { out->why = "mesh not in the cache"; break; }
        const uint32_t vertexCount = static_cast<uint32_t>(md->vertices.size() / md->vertexStride);
        const GpuAttr pos = out->layout.position;
        if (pos.offset + positionBytes(pos.format) > md->vertexStride) { out->why = "position does not fit the vertex"; break; }
        bool indicesOk = true;
        for (uint32_t i : md->indices) {
            if (i >= vertexCount) { indicesOk = false; break; }
        }
        if (!indicesOk) { out->why = "index outside the vertex data"; break; }

        std::vector<uint32_t> indices;
        indices.reserve(md->indices.size());
        const auto addCluster = [&](const uint32_t* idx, uint32_t count) {
            GpuCluster c = {};
            c.firstIndex = static_cast<uint32_t>(indices.size());
            c.indexCount = count;
            boundIndices(*md, pos, idx, count, c.sphere);
            indices.insert(indices.end(), idx, idx + count);
            out->clusters.push_back(c);
        };
        const auto addChunked = [&](uint32_t first, uint32_t count, float error) {
            LodInfo lod;
            lod.firstCluster = static_cast<uint32_t>(out->clusters.size());
            lod.error = error;
            count -= count % 3;
            for (uint32_t at = 0; at < count; at += kClusterIndices) {
                addCluster(md->indices.data() + first + at, std::min(kClusterIndices, count - at));
            }
            lod.clusterCount = static_cast<uint32_t>(out->clusters.size()) - lod.firstCluster;
            if (lod.clusterCount) out->lods.push_back(lod);
        };

        // LOD 0: the cache's meshlets when it built them (packing described in asset_cache.h),
        // otherwise the index range cut into runs of 124 triangles.
        const std::vector<uint32_t>& co = md->clusterOffsets;
        bool usedMeshlets = false;
        if (co.size() >= 3) {
            const uint64_t n = co[0], v = co[1], t = co[2];
            const uint64_t words = 3 + 4 * n + v + (t + 3) / 4;
            if (n > 0 && words <= co.size()) {
                const uint32_t* meshletVerts = co.data() + 3 + 4 * n;
                const uint8_t* tris = reinterpret_cast<const uint8_t*>(co.data() + 3 + 4 * n + v);
                LodInfo lod;
                bool ok = true;
                std::vector<uint32_t> scratch;
                for (uint64_t m = 0; m < n && ok; ++m) {
                    const uint32_t* h = co.data() + 3 + 4 * m;
                    const uint64_t vOff = h[0], tOff = h[1], vCount = h[2], tCount = h[3];
                    if (vOff + vCount > v || tOff + tCount * 3 > t || tCount == 0) { ok = false; break; }
                    scratch.resize(size_t(tCount) * 3);
                    for (size_t k = 0; k < scratch.size(); ++k) {
                        const uint32_t local = tris[tOff + k];
                        if (local >= vCount || meshletVerts[vOff + local] >= vertexCount) { ok = false; break; }
                        scratch[k] = meshletVerts[vOff + local];
                    }
                    if (ok) addCluster(scratch.data(), static_cast<uint32_t>(scratch.size()));
                }
                if (ok) {
                    lod.clusterCount = static_cast<uint32_t>(out->clusters.size());
                    out->lods.push_back(lod);
                    usedMeshlets = true;
                } else {
                    out->clusters.clear();
                    indices.clear();
                }
            }
        }
        const auto inRange = [&](const MeshLod& l) { return uint64_t(l.firstIndex) + l.indexCount <= md->indices.size(); };
        if (!usedMeshlets) {
            if (md->lods.empty()) addChunked(0, static_cast<uint32_t>(md->indices.size()), 0);
            else if (inRange(md->lods[0])) addChunked(md->lods[0].firstIndex, md->lods[0].indexCount, 0);
        }
        if (out->lods.empty()) { out->why = "no triangles"; break; }
        out->lod0IndexCount = static_cast<uint32_t>(indices.size());
        for (size_t l = 1; l < md->lods.size(); ++l) {
            if (inRange(md->lods[l])) addChunked(md->lods[l].firstIndex, md->lods[l].indexCount, md->lods[l].error);
        }

        if (md->boundsRadius > 0) {
            std::memcpy(out->sphere, md->boundsCenter, 12);
            out->sphere[3] = md->boundsRadius;
        } else {
            boundIndices(*md, pos, md->indices.data(), static_cast<uint32_t>(md->indices.size()), out->sphere);
        }
        out->stride = md->vertexStride;
        out->vertexBytes = (md->vertices.size() + 3) & ~size_t(3);
        out->indexBytes = indices.size() * 4;
        if (!self->gpu_->createBuffer(out->vertexBytes + out->indexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ,
                                      D3D12_HEAP_TYPE_UPLOAD, L"rtg mesh upload", out->upload)) { out->why = "out of upload memory"; break; }
        void* mapped = nullptr;
        const D3D12_RANGE none = {0, 0};
        if (FAILED(out->upload.res()->Map(0, &none, &mapped))) { out->why = "upload buffer could not be mapped"; break; }
        std::memcpy(mapped, md->vertices.data(), md->vertices.size());
        std::memcpy(static_cast<uint8_t*>(mapped) + out->vertexBytes, indices.data(), out->indexBytes);
        out->upload.res()->Unmap(0, nullptr);
        out->ok = true;
    } while (false);
    // The cache keeps its copy on disk; ours is in the upload buffer now.
    if (out->ok) assetCache().unloadMesh(key);
    std::lock_guard<std::mutex> lock(self->mu_);
    self->finishedMeshes_.push_back(std::move(out));
}

void Scene::prepareTextureJob(Scene* self, TextureKey key) {
    ScopedThreadTime timed;
    auto out = std::make_unique<PreparedTexture>();
    out->key = key;
    do {
        const TextureData* td = assetCache().texture(key);
        if (!td || td->width == 0 || td->height == 0 || td->mips == 0 || td->mips > 15 || td->pixels.empty()) break;
        ID3D12Device* device = self->gpu_->device;
        D3D12_RESOURCE_DESC full = {};
        full.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        full.Width = td->width;
        full.Height = td->height;
        full.DepthOrArraySize = 1;
        full.MipLevels = static_cast<UINT16>(td->mips);
        full.Format = stripSrgb(static_cast<DXGI_FORMAT>(td->format));
        full.SampleDesc.Count = 1;
        // Row sizes of the captured data: rows are packed tightly, largest mip first.
        UINT rows[16];
        UINT64 rowBytes[16];
        device->GetCopyableFootprints(&full, 0, td->mips, 0, nullptr, rows, rowBytes, nullptr);
        uint64_t sourceOffset[16], at = 0;
        for (uint32_t m = 0; m < td->mips; ++m) {
            sourceOffset[m] = at;
            at += uint64_t(rows[m]) * rowBytes[m];
        }
        if (at == 0 || at > td->pixels.size()) break;   // not the layout we expect: leave the texture out

        // Lower quality settings leave out the largest mips of big textures to save video memory.
        uint32_t skip = settings().quality >= 2 ? 0u : settings().quality == 1 ? 1u : 2u;
        while (skip > 0 && (skip >= td->mips || (td->width >> skip) < 256 || (td->height >> skip) < 256)) --skip;
        D3D12_RESOURCE_DESC desc = full;
        desc.Width = std::max<uint64_t>(1, td->width >> skip);
        desc.Height = std::max<uint32_t>(1, td->height >> skip);
        desc.MipLevels = static_cast<UINT16>(td->mips - skip);
        // Block-compressed textures must keep sizes that are multiples of four at the top level.
        const bool blockCompressed = rows[0] != td->height;
        if (skip > 0 && blockCompressed && ((desc.Width & 3) != 0 || (desc.Height & 3) != 0)) {
            desc = full;
            skip = 0;
        }
        out->footprints.resize(desc.MipLevels);
        UINT64 total = 0;
        device->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0, out->footprints.data(), nullptr, nullptr, &total);
        if (!self->gpu_->createTexture(desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, L"rtg texture", out->texture)) break;
        if (!self->gpu_->createBuffer(total, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_HEAP_TYPE_UPLOAD,
                                      L"rtg texture upload", out->upload)) break;
        void* mapped = nullptr;
        const D3D12_RANGE none = {0, 0};
        if (FAILED(out->upload.res()->Map(0, &none, &mapped))) break;
        for (uint32_t m = 0; m < desc.MipLevels; ++m) {
            const uint32_t sm = m + skip;
            const uint8_t* src = td->pixels.data() + sourceOffset[sm];
            uint8_t* dst = static_cast<uint8_t*>(mapped) + out->footprints[m].Offset;
            for (UINT r = 0; r < rows[sm]; ++r) {
                std::memcpy(dst + size_t(r) * out->footprints[m].Footprint.RowPitch, src + size_t(r) * rowBytes[sm], rowBytes[sm]);
            }
        }
        out->upload.res()->Unmap(0, nullptr);
        out->format = desc.Format;
        out->bytes = total;
        out->ok = true;
    } while (false);
    if (out->ok) assetCache().unloadTexture(key);
    std::lock_guard<std::mutex> lock(self->mu_);
    self->finishedTextures_.push_back(std::move(out));
}

// ---------------------------------------------------------------------------------------------
// Per frame (render thread)

void Scene::update(UploadRing& ring) {
    ScopedThreadTime timed;
    ring_ = &ring;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (materials_.count() == 0) {
            MaterialDesc plain;
            plain.familyKnown = true;
            materialForLocked(plain);
        }
        integrateLoadsLocked();
        updateLandLocked();
        pollStaticModelsLocked();
    }
    followMap();
}

void Scene::integrateLoadsLocked() {
    uint64_t budget = kLoadBudgetBytes;
    size_t taken = 0;
    for (; taken < finishedMeshes_.size() && budget > 0; ++taken) {
        Prepared& p = *finishedMeshes_[taken];
        --meshesLoading_;
        const auto it = meshes_.find(p.key);
        if (it == meshes_.end()) continue;
        MeshEntry& e = it->second;
        if (!p.ok) {
            e.state = MeshEntry::Failed;
            ++meshesFailed_;
            RTG_LOGW("render", "mesh %016llx cannot be drawn: %s", static_cast<unsigned long long>(p.key), p.why);
            continue;
        }
        // Vertices go into a page (read by the vertex shader through the descriptor heap).
        Table* page = nullptr;
        if (!vertexPages_.empty() && vertexPages_.back()->bytes() + p.vertexBytes <= vertexPageCapacity_.back()) {
            page = vertexPages_.back().get();
        } else {
            auto fresh = std::make_unique<Table>();
            const uint64_t capacity = std::max(kVertexPageBytes, p.vertexBytes);
            if (!fresh->init(*gpu_, 4, capacity, true, L"rtg vertex page")) {
                e.state = MeshEntry::Failed;
                ++meshesFailed_;
                continue;
            }
            vertexPages_.push_back(std::move(fresh));
            vertexPageCapacity_.push_back(capacity);
            page = vertexPages_.back().get();
        }
        const uint64_t vertexOffset = page->append(p.vertexBytes);
        page->write(vertexOffset, p.upload.res(), 0, p.vertexBytes);
        const uint64_t indexOffset = indices_.append(p.indexBytes);
        indices_.write(indexOffset, p.upload.res(), p.vertexBytes, p.indexBytes);

        e.partIndex = parts_.count();
        e.part.vbSrv = page->srv();
        e.part.vertexOffset = static_cast<uint32_t>(vertexOffset);
        e.part.stride = p.stride;
        e.part.position = p.layout.position;
        e.part.normal = p.layout.normal;
        e.part.tangent = p.layout.tangent;
        e.part.uv = e.secondUv ? p.layout.uv1 : p.layout.uv;
        e.part.boneIndices = p.layout.boneIndices;
        e.part.boneWeights = p.layout.boneWeights;
        parts_.writeData(*ring_, parts_.append(sizeof(GpuPart)), &e.part, sizeof(GpuPart));

        const uint32_t clusterBase = clusters_.count();
        const uint32_t indexBase = static_cast<uint32_t>(indexOffset / 4);
        for (GpuCluster& c : p.clusters) {
            c.firstIndex += indexBase;
            c.part = e.partIndex;
        }
        const uint64_t clusterBytes = p.clusters.size() * sizeof(GpuCluster);
        clusters_.writeData(*ring_, clusters_.append(clusterBytes), p.clusters.data(), clusterBytes);
        e.lods = std::move(p.lods);
        for (LodInfo& l : e.lods) l.firstCluster += clusterBase;
        std::memcpy(e.sphere, p.sphere, sizeof(e.sphere));
        e.lod0FirstIndex = indexBase;
        e.lod0IndexCount = p.lod0IndexCount;
        e.state = MeshEntry::Ready;
        if (e.soloModel != kNone) writeSoloModelLocked(e);
        gpu_->retire(p.upload.alloc);   // the queued copies read it this frame
        geometryBytes_ += p.vertexBytes + p.indexBytes;
        budget -= std::min(budget, p.vertexBytes + p.indexBytes);
    }
    finishedMeshes_.erase(finishedMeshes_.begin(), finishedMeshes_.begin() + static_cast<ptrdiff_t>(taken));

    taken = 0;
    for (; taken < finishedTextures_.size() && budget > 0; ++taken) {
        std::unique_ptr<PreparedTexture>& t = finishedTextures_[taken];
        --texturesLoading_;
        if (!t->ok) continue;   // the slot keeps showing white
        budget -= std::min(budget, t->bytes);
        textureBytes_ += t->bytes;
        texturesToCopy_.push_back(std::move(t));
    }
    finishedTextures_.erase(finishedTextures_.begin(), finishedTextures_.begin() + static_cast<ptrdiff_t>(taken));
}

bool Scene::flush(ID3D12GraphicsCommandList* cmd) {
    std::lock_guard<std::mutex> lock(mu_);
    bool ok = true;
    for (Table* t : {&models_, &lods_, &ranges_, &clusters_, &parts_, &materials_, &staticInstances_, &indices_}) ok = t->flush(cmd) && ok;
    for (auto& page : vertexPages_) ok = page->flush(cmd) && ok;
    if (landPage_) ok = landPage_->flush(cmd) && ok;

    if (whiteNeedsUpload_ && ring_) {
        const UploadSlice s = ring_->alloc(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        if (s.cpu) {
            std::memset(s.cpu, 0xFF, 4);
            D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
            dst.pResource = whiteTexture_->GetResource();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            src.pResource = s.res;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint.Offset = s.offset;
            src.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
            cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            const D3D12_RESOURCE_BARRIER b = transitionBarrier(dst.pResource, D3D12_RESOURCE_STATE_COPY_DEST, kReadState);
            cmd->ResourceBarrier(1, &b);
            whiteNeedsUpload_ = false;
        }
    }
    for (std::unique_ptr<PreparedTexture>& t : texturesToCopy_) {
        ID3D12Resource* tex = t->texture->GetResource();
        for (uint32_t m = 0; m < t->footprints.size(); ++m) {
            D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
            dst.pResource = tex;
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = m;
            src.pResource = t->upload.res();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = t->footprints[m];
            cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }
        const D3D12_RESOURCE_BARRIER b = transitionBarrier(tex, D3D12_RESOURCE_STATE_COPY_DEST, kReadState);
        cmd->ResourceBarrier(1, &b);
        // The slot showed white until now. Frames already submitted may read either view; both stay valid.
        const auto it = textures_.find(t->key);
        if (it != textures_.end()) gpu_->device->CreateShaderResourceView(tex, nullptr, gpu_->slotCpu(it->second.srv));
        gpu_->retire(t->upload.alloc);
        textureHold_.push_back(t->texture);
    }
    texturesToCopy_.clear();
    return ok;
}

// ---------------------------------------------------------------------------------------------
// Models, materials, textures

Scene::MeshEntry* Scene::requestMeshLocked(MeshKey mesh, ShaderKey vs) {
    const auto it = meshes_.find(mesh);
    if (it != meshes_.end()) return &it->second;
    // Not remembered as a failure: the capture may store this mesh later.
    if (mesh == 0 || !assetCache().hasMesh(mesh)) return nullptr;
    MeshEntry& e = meshes_[mesh];
    e.vs = vs;
    e.part.material = kNone;
    ++meshesLoading_;
    Scene* self = this;
    jobs::run([self, mesh, vs] { prepareMeshJob(self, mesh, vs); }, loads_, jobs::Priority::Background);
    return &e;
}

uint32_t Scene::newModelSlotLocked(MeshKey soloMesh) {
    const uint32_t slot = models_.count();
    const GpuModel empty = {};   // lodCount 0: draws nothing until it is filled in
    models_.writeData(*ring_, models_.append(sizeof(GpuModel)), &empty, sizeof(empty));
    modelMesh_.push_back(soloMesh);
    return slot;
}

void Scene::writeModelLocked(uint32_t slot, const float sphere[4], const std::vector<std::vector<LodInfo>>& levels,
                             const std::vector<float>& errors) {
    GpuModel m = {};
    std::memcpy(m.sphere, sphere, sizeof(m.sphere));
    m.firstLod = lods_.count();
    m.lodCount = static_cast<uint32_t>(levels.size());
    std::vector<GpuLod> lods(levels.size());
    std::vector<GpuRange> ranges;
    const uint32_t rangeBase = ranges_.count();
    for (size_t l = 0; l < levels.size(); ++l) {
        lods[l].firstRange = rangeBase + static_cast<uint32_t>(ranges.size());
        lods[l].rangeCount = static_cast<uint32_t>(levels[l].size());
        lods[l].error = errors[l];
        for (const LodInfo& r : levels[l]) ranges.push_back({r.firstCluster, r.clusterCount});
    }
    lods_.writeData(*ring_, lods_.append(lods.size() * sizeof(GpuLod)), lods.data(), lods.size() * sizeof(GpuLod));
    ranges_.writeData(*ring_, ranges_.append(ranges.size() * sizeof(GpuRange)), ranges.data(), ranges.size() * sizeof(GpuRange));
    models_.writeData(*ring_, uint64_t(slot) * sizeof(GpuModel), &m, sizeof(m));
}

void Scene::writeSoloModelLocked(const MeshEntry& e) {
    std::vector<std::vector<LodInfo>> levels;
    std::vector<float> errors;
    for (const LodInfo& l : e.lods) {
        levels.push_back({l});
        errors.push_back(l.error);
    }
    writeModelLocked(e.soloModel, e.sphere, levels, errors);
}

uint32_t Scene::modelForMesh(MeshKey mesh, ShaderKey vs, bool& loading, const float* uvRows, bool secondUv) {
    loading = false;
    std::lock_guard<std::mutex> lock(mu_);
    MeshEntry* e = requestMeshLocked(mesh, vs);
    if (!e || e->state == MeshEntry::Failed) return kNone;
    if (uvRows && !(e->part.flags & kPartUvRows)) {
        // Part of how the mesh is stored (its coordinates are whole numbers), so one draw's rows serve all.
        e->part.flags |= kPartUvRows;
        std::memcpy(e->part.uvRow0, uvRows, 16);
        std::memcpy(e->part.uvRow1, uvRows + 4, 16);
        e->secondUv = secondUv;
        if (e->partIndex != kNone && secondUv) {   // already on the GPU with the first coordinate
            const ShaderInfo* info = shaderTable().find(e->vs);
            if (info) e->part.uv = layoutFor(*info).uv1;
        }
        if (e->partIndex != kNone) parts_.writeData(*ring_, uint64_t(e->partIndex) * sizeof(GpuPart), &e->part, sizeof(GpuPart));
    }
    if (e->state == MeshEntry::Loading) {
        loading = true;
        return kNone;
    }
    if (e->soloModel == kNone) {
        e->soloModel = newModelSlotLocked(mesh);
        writeSoloModelLocked(*e);
    }
    return e->soloModel;
}

bool Scene::wholeMesh(uint32_t model, uint32_t& firstIndex, uint32_t& indexCount, uint32_t& firstCluster, float sphere[4]) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (model >= modelMesh_.size() || modelMesh_[model] == 0) return false;
    const auto it = meshes_.find(modelMesh_[model]);
    if (it == meshes_.end() || it->second.state != MeshEntry::Ready || it->second.lods.empty()) return false;
    firstIndex = it->second.lod0FirstIndex;
    indexCount = it->second.lod0IndexCount;
    firstCluster = it->second.lods[0].firstCluster;
    std::memcpy(sphere, it->second.sphere, 16);
    return true;
}

uint32_t Scene::textureSlotLocked(TextureKey key) {
    if (key == 0) return kNone;
    const auto it = textures_.find(key);
    if (it != textures_.end()) return it->second.srv;
    if (!assetCache().hasTexture(key)) return kNone;   // never captured (or not yet): the caller uses its default
    TextureEntry& t = textures_[key];
    t.srv = gpu_->allocSlot();
    if (t.srv == kNone) return kNone;
    gpu_->device->CopyDescriptorsSimple(1, gpu_->slotCpu(t.srv), gpu_->slotCpu(whiteSrv_), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    ++texturesLoading_;
    Scene* self = this;
    jobs::run([self, key] { prepareTextureJob(self, key); }, loads_, jobs::Priority::Background);
    return t.srv;
}

uint32_t Scene::materialFor(const MaterialDesc& desc) {
    std::lock_guard<std::mutex> lock(mu_);
    return materialForLocked(desc);
}

uint32_t Scene::materialForLocked(const MaterialDesc& d) {
    // Hash the fields one by one: the struct has padding.
    struct Key {
        uint64_t ps, albedo, normal, specular, extra0, extra1;
        uint32_t family, normalInAG;
        float alphaRef, baseColor[4], specColor[4];
        uint32_t pad;
    } key = {};
    key.ps = d.ps; key.albedo = d.albedo; key.normal = d.normal; key.specular = d.specular; key.extra0 = d.extra0; key.extra1 = d.extra1;
    key.family = d.family; key.normalInAG = d.normalInAG ? 1u : 0u; key.alphaRef = d.alphaRef;
    std::memcpy(key.baseColor, d.baseColor, 16);
    std::memcpy(key.specColor, d.specColor, 16);
    const Hash64 h = hash64(&key, sizeof(key));
    const auto it = materialIndex_.find(h);
    if (it != materialIndex_.end()) return it->second;

    GpuMaterial m = {};
    m.family = d.family;
    const uint32_t bin = d.family == FamilyFoliage ? BinAlphaTest : (d.family == FamilyGlass || d.family == FamilyEffectAlpha ||
                                                                      d.family == FamilyEffectAdditive) ? BinBlend : BinOpaque;
    m.flags = bin | (d.normalInAG ? kMatNormalInAG : 0u);
    const uint32_t albedo = textureSlotLocked(d.albedo);
    m.albedo = albedo == kNone ? whiteSrv_ : albedo;
    m.normal = textureSlotLocked(d.normal);
    m.specular = textureSlotLocked(d.specular);
    m.extra0 = textureSlotLocked(d.extra0);
    m.extra1 = textureSlotLocked(d.extra1);
    m.alphaRef = d.alphaRef;
    std::memcpy(m.baseColor, d.baseColor, 16);
    std::memcpy(m.specColor, d.specColor, 16);
    const uint32_t index = materials_.count();
    materials_.writeData(*ring_, materials_.append(sizeof(GpuMaterial)), &m, sizeof(m));
    materialIndex_[h] = index;
    if (!d.familyKnown) {
        // Unknown materials are drawn with the plain fallback, never left out, and listed once each.
        ++unknownMaterials_;
        if (!unknownLogged_[d.ps]) {
            unknownLogged_[d.ps] = true;
            RTG_LOGI("render", "pixel shader %016llx has no known material family: plain fallback",
                     static_cast<unsigned long long>(d.ps));
        }
    }
    return index;
}

// ---------------------------------------------------------------------------------------------
// Static map objects

void Scene::buildStaticInstances(uint32_t first, uint32_t count, GpuInstance* out) const {
    const MapDb& db = mapDb();
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t id = first + i;
        const MapObject& o = db.object(id);
        GpuInstance& g = out[i];
        staticWorld(o, g.world);
        const uint32_t dbModel = db.modelIndexOf(id);
        g.model = dbModel < dbModelToStatic_.size() ? staticModels_[dbModelToStatic_[dbModel]].gpuModel : 0;
        g.material = kNone;
        g.flags = kInstStaticSpace | ((o.flags & (MapHidden | MapDestroyed)) || dbModel >= dbModelToStatic_.size() ? kInstHidden : 0u);
        g.dyn = kNone;
    }
}

void Scene::followMap() {
    MapDb& db = mapDb();
    const uint32_t total = static_cast<uint32_t>(db.size());
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (total < staticUploaded_) {
            // A different map was opened: start the instances again. Geometry already loaded stays.
            staticUploaded_ = 0;
            dbModelToStatic_.clear();
            pendingChanges_.clear();
            coveredCache_.clear();
            for (StaticModel& m : staticModels_) m.uses = 0;
            mapChangeCounter_ = db.changeCounter();
        }
        const uint32_t dbModels = db.modelCount();
        for (uint32_t i = static_cast<uint32_t>(dbModelToStatic_.size()); i < dbModels; ++i) {
            const std::string path = db.modelPath(i);
            auto it = staticModelByPath_.find(path);
            if (it == staticModelByPath_.end()) {
                StaticModel m;
                m.path = path;
                m.gpuModel = newModelSlotLocked(0);
                it = staticModelByPath_.emplace(path, static_cast<uint32_t>(staticModels_.size())).first;
                staticModels_.push_back(std::move(m));
            }
            dbModelToStatic_.push_back(it->second);
        }
        // Use counts change while the map scan is still coming in.
        for (uint32_t i = 0; i < dbModels; ++i) staticModels_[dbModelToStatic_[i]].uses = db.modelUseCount(i);
    }

    // New objects, a batch per frame, built on all cores straight into upload memory.
    const uint32_t batch = std::min(kStaticBatch, total - staticUploaded_);
    if (batch > 0) {
        const uint64_t bytes = uint64_t(batch) * sizeof(GpuInstance);
        const UploadSlice slice = ring_->alloc(bytes);
        if (slice.cpu) {
            GpuInstance* out = reinterpret_cast<GpuInstance*>(slice.cpu);
            const uint32_t first = staticUploaded_;
            jobs::parallelFor(batch, 4096, [this, out, first](uint32_t b, uint32_t e) {
                ScopedThreadTime timed;
                buildStaticInstances(first + b, e - b, out + b);
            });
            const uint64_t at = uint64_t(first) * sizeof(GpuInstance);
            if (at + bytes > staticInstances_.bytes()) staticInstances_.append(at + bytes - staticInstances_.bytes());
            staticInstances_.write(at, slice.res, slice.offset, bytes);
            staticUploaded_ += batch;
        }
    }

    // Edits (destroyed, hidden, restored, added by a mission): only those objects are rewritten.
    const uint64_t counter = db.changeCounter();
    if (counter != mapChangeCounter_) {
        std::vector<uint32_t> ids;
        db.changesSince(mapChangeCounter_, ids);
        mapChangeCounter_ = counter;
        for (uint32_t id : ids) {
            if (id < staticUploaded_) pendingChanges_.push_back(id);
        }
        std::lock_guard<std::mutex> lock(mu_);
        coveredCache_.clear();
    }
    uint32_t done = 0;
    while (!pendingChanges_.empty() && done < kChangesPerFrame) {
        const uint32_t id = pendingChanges_.back();
        pendingChanges_.pop_back();
        if (id >= staticUploaded_ || id >= total) continue;
        GpuInstance g;
        buildStaticInstances(id, 1, &g);
        staticInstances_.writeData(*ring_, uint64_t(id) * sizeof(GpuInstance), &g, sizeof(g));
        ++done;
    }
    mapComplete_ = db.complete() && staticUploaded_ == total && pendingChanges_.empty();
}

void Scene::pollStaticModelsLocked() {
    const uint32_t n = static_cast<uint32_t>(staticModels_.size());
    for (uint32_t step = 0; step < std::min(n, kModelPollsPerFrame); ++step) {
        staticPollCursor_ = (staticPollCursor_ + 1) % n;
        StaticModel& m = staticModels_[staticPollCursor_];
        if (m.state == StaticModel::Ready || m.state == StaticModel::Failed || m.uses == 0) continue;
        if (m.state == StaticModel::NoRecord) {
            const ModelRecord* rec = assetCache().model(m.path);
            if (!rec) continue;   // the capture trial has not reached this model yet
            std::vector<MeshKey> pieces;
            std::vector<uint32_t> steps;
            bool missing = false;
            for (const ModelPiece& piece : rec->pieces) {
                const MaterialRecord* mat = assetCache().material(piece.material);
                if (!mat) continue;
                ShaderBinding binding;
                binding.vs = mat->vs;
                binding.ps = mat->ps;
                // Shadow and depth-only pieces are Arma's other passes of the same model: not drawn here.
                if (!worldRole(shaderTable().roleOf(binding))) continue;
                MeshEntry* e = requestMeshLocked(piece.mesh, mat->vs);
                if (!e) { missing = true; break; }
                if (e->part.material == kNone) {
                    const ShaderInfo* ps = shaderTable().find(mat->ps);
                    MaterialDesc desc;
                    desc.ps = mat->ps;
                    if (ps) desc.family = familyFromName(ps->material, desc.familyKnown);
                    describeTextures(ps, mat->textures, desc);
                    e->part.material = materialForLocked(desc);
                    if (e->partIndex != kNone) parts_.writeData(*ring_, uint64_t(e->partIndex) * sizeof(GpuPart), &e->part, sizeof(GpuPart));
                }
                if (std::find(e->staticModels.begin(), e->staticModels.end(), staticPollCursor_) == e->staticModels.end()) {
                    e->staticModels.push_back(staticPollCursor_);
                }
                pieces.push_back(piece.mesh);
                steps.push_back(piece.stepMask);
            }
            // No world-pass piece yet usually means the table does not name this model's shaders.
            if (missing || pieces.empty()) continue;
            m.pieces = std::move(pieces);
            m.pieceSteps = std::move(steps);
            m.steps = rec->steps;
            m.armaLods = rec->armaLodsSeen;
            m.state = StaticModel::WaitingForMeshes;
        }
        if (m.state == StaticModel::WaitingForMeshes) tryFinishStaticModelLocked(m);
    }
}

void Scene::tryFinishStaticModelLocked(StaticModel& m) {
    std::vector<const MeshEntry*> entries;
    for (MeshKey k : m.pieces) {
        const auto it = meshes_.find(k);
        if (it == meshes_.end() || it->second.state == MeshEntry::Failed) {
            m.state = StaticModel::Failed;
            RTG_LOGW("render", "model %s cannot be drawn: a piece is missing", m.path.c_str());
            return;
        }
        if (it->second.state != MeshEntry::Ready) return;
        entries.push_back(&it->second);
    }
    std::vector<std::vector<LodInfo>> levels;
    std::vector<float> errors;
    if (m.armaLods && m.steps > 1) {
        // Arma's own detail levels: step 0 was the farthest distance of the trial, so walk from the
        // nearest step outwards. Their switch distances are not known: error 0 selects by size on screen.
        uint64_t previous = 0;
        for (uint32_t s = m.steps; s-- > 0;) {
            std::vector<LodInfo> level;
            uint64_t signature = 0;
            for (size_t p = 0; p < entries.size(); ++p) {
                if (!((m.pieceSteps[p] >> s) & 1u)) continue;
                level.push_back(entries[p]->lods[0]);
                signature = signature * 1099511628211ull + p + 1;
            }
            if (level.empty() || signature == previous) continue;
            previous = signature;
            levels.push_back(std::move(level));
            errors.push_back(0.0f);
        }
    }
    if (levels.empty()) {
        // Generated detail levels: level i takes each piece's level i (or its last).
        size_t most = 0;
        for (const MeshEntry* e : entries) most = std::max(most, e->lods.size());
        for (size_t l = 0; l < most; ++l) {
            std::vector<LodInfo> level;
            float error = 0;
            for (const MeshEntry* e : entries) {
                const LodInfo& lod = e->lods[std::min(l, e->lods.size() - 1)];
                level.push_back(lod);
                error = std::max(error, lod.error);
            }
            levels.push_back(std::move(level));
            errors.push_back(l == 0 ? 0.0f : error);
        }
    }
    // Sphere around the pieces' spheres. A piece without bounds makes the whole model uncullable.
    float sphere[4] = {};
    bool bounded = true;
    for (const MeshEntry* e : entries) {
        bounded = bounded && e->sphere[3] > 0;
        for (int a = 0; a < 3; ++a) sphere[a] += e->sphere[a] / static_cast<float>(entries.size());
    }
    if (bounded) {
        for (const MeshEntry* e : entries) {
            const float dx = e->sphere[0] - sphere[0], dy = e->sphere[1] - sphere[1], dz = e->sphere[2] - sphere[2];
            sphere[3] = std::max(sphere[3], std::sqrt(dx * dx + dy * dy + dz * dz) + e->sphere[3]);
        }
    }
    writeModelLocked(m.gpuModel, sphere, levels, errors);
    m.state = StaticModel::Ready;
}

bool Scene::coveredByStatic(MeshKey mesh, const Mat34& world) {
    // Map coordinates of the draw: render axes are (east, up, north).
    const double x = world.m[3], y = world.m[11], z = world.m[7];
    struct { uint64_t mesh; int64_t qx, qy, qz; } keyData = {mesh, static_cast<int64_t>(std::floor(x * 4)), static_cast<int64_t>(std::floor(y * 4)),
                                                              static_cast<int64_t>(std::floor(z * 4))};
    const Hash64 key = hash64(&keyData, sizeof(keyData));
    std::vector<uint32_t> models;
    uint32_t uploaded = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const auto e = meshes_.find(mesh);
        if (e == meshes_.end() || e->second.staticModels.empty()) return false;
        const auto c = coveredCache_.find(key);
        if (c != coveredCache_.end()) return c->second;
        models = e->second.staticModels;
        uploaded = staticUploaded_;
    }
    bool covered = false, checked = false, mismatch = false;
    const MapDb& db = mapDb();
    db.forEachInBox(x - 0.3, y - 0.3, x + 0.3, y + 0.3, [&](const MapObject& o) {
        if (covered || o.id >= uploaded || (o.flags & (MapHidden | MapDestroyed)) || std::fabs(o.pos.z - z) > 0.5) return;
        const uint32_t dbModel = db.modelIndexOf(o.id);
        // dbModelToStatic_ only grows on the render thread between frames, never while jobs run.
        if (dbModel >= dbModelToStatic_.size() ||
            std::find(models.begin(), models.end(), dbModelToStatic_[dbModel]) == models.end()) return;
        covered = true;
        // Arma's transform for this object against the one we built from the map database.
        float ours[12];
        staticWorld(o, ours);
        checked = true;
        for (int i = 0; i < 12; ++i) {
            const float tolerance = (i % 4 == 3) ? 0.3f : 0.05f * o.scale;
            if (std::fabs(ours[i] - world.m[i]) > tolerance) mismatch = true;
        }
    });
    std::lock_guard<std::mutex> lock(mu_);
    if (coveredCache_.size() >= kCoveredCacheMax) coveredCache_.clear();
    coveredCache_[key] = covered;
    if (checked) {
        ++transformChecks_;
        if (mismatch) ++transformMismatches_;
    }
    return covered;
}

bool Scene::staticTransformsTrusted() const {
    std::lock_guard<std::mutex> lock(mu_);
    // Trusted until Arma's own draws have said otherwise often enough to rule out a few moving parts.
    return transformChecks_ < 32 || transformMismatches_ * 4 <= transformChecks_;
}

SceneCounts Scene::counts() const {
    std::lock_guard<std::mutex> lock(mu_);
    SceneCounts c;
    c.staticObjects = staticUploaded_;
    for (const StaticModel& m : staticModels_) {
        if (m.uses == 0) continue;
        ++c.staticModelsUsed;
        if (m.state == StaticModel::Ready) ++c.staticModelsReady;
    }
    c.meshesLoading = meshesLoading_;
    c.texturesLoading = texturesLoading_;
    c.meshesFailed = meshesFailed_;
    c.unknownMaterials = unknownMaterials_;
    c.geometryBytes = geometryBytes_;
    c.textureBytes = textureBytes_;
    c.staticComplete = mapComplete_ && c.staticModelsReady == c.staticModelsUsed;
    return c;
}

void Scene::fillTableIndices(FrameConstants& fc) const {
    fc.staticInstancesSrv = staticInstances_.srv();
    fc.modelsSrv = models_.srv();
    fc.lodsSrv = lods_.srv();
    fc.rangesSrv = ranges_.srv();
    fc.clustersSrv = clusters_.srv();
    fc.partsSrv = parts_.srv();
    fc.materialsSrv = materials_.srv();
}

D3D12_INDEX_BUFFER_VIEW Scene::indexView() const {
    D3D12_INDEX_BUFFER_VIEW v = {};
    v.BufferLocation = indices_.va();
    v.SizeInBytes = static_cast<UINT>(std::max<uint64_t>(indices_.bytes(), 4));
    v.Format = DXGI_FORMAT_R32_UINT;
    return v;
}

}  // namespace rtg::render
