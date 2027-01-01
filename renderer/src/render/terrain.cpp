// Stage 2.5: land drawn to the map edge, from the terrain heights in the map database.
//
// The whole map becomes one coarse mesh in square tiles, each with four levels of detail, drawn through
// the same GPU culling as everything else. Two rules keep it free of gaps:
//   - Every vertex takes the LOWEST height found around it (as far as its neighbours). The surface is
//     therefore never above the true ground, so it cannot poke through the detailed terrain near the
//     camera, and where that terrain ends this land is already underneath it.
//   - Every tile has a skirt hanging from its rim as deep as the tile is tall, which closes the cracks
//     between neighbouring tiles drawn at different levels of detail.
// Fair play: this land is clipped at the frame's far plane like everything else, and that plane is
// Arma's own (the server's view distance), so no player sees land the others do not. Showing land
// beyond it needs a server-side opt-in and must not become a client setting.
// Colour: level 1 has no way to learn the map's satellite image (assets are never read from files), so
// the land is one plain colour under the frame's lighting and fog. See docs/TESTING_B.md.
#include "render/scene.h"
#include "render/moving.h"
#include "render/thread_stats.h"
#include "core/config.h"
#include "core/jobs.h"
#include "core/log.h"
#include "world/map_db.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rtg::render {
namespace {

constexpr uint32_t kTileQuads = 32;          // quads along a tile edge at the finest level
constexpr float kBelowGround = 0.1f;         // metres under the lowest height found, against z-fighting
constexpr float kLandColour[3] = {0.23f, 0.22f, 0.17f};   // plain earth; stands in for the satellite image

struct LandVertex { float pos[3]; int8_t normal[4]; };
static_assert(sizeof(LandVertex) == 16, "matches the part layout below");

// The build is one background job and its loops run inside it: a job here never waits on other jobs.
template <class Fn>
void forRange(uint32_t count, Fn&& fn) { fn(0u, count); }

// Smallest value within 'reach' entries either side, along one axis of a square grid.
void minAlong(const std::vector<float>& in, std::vector<float>& out, uint32_t n, uint32_t reach, bool rows) {
    out.resize(in.size());
    forRange(n, [&](uint32_t begin, uint32_t end) {
        for (uint32_t a = begin; a < end; ++a) {
            for (uint32_t b = 0; b < n; ++b) {
                const uint32_t lo = b > reach ? b - reach : 0, hi = std::min(n - 1, b + reach);
                float m = rows ? in[size_t(lo) * n + a] : in[size_t(a) * n + lo];
                for (uint32_t k = lo + 1; k <= hi; ++k) m = std::min(m, rows ? in[size_t(k) * n + a] : in[size_t(a) * n + k]);
                (rows ? out[size_t(b) * n + a] : out[size_t(a) * n + b]) = m;
            }
        }
    });
}

}  // namespace

void Scene::prepareLandJob(Scene* self, std::shared_ptr<const TerrainInfo> terrain, uint32_t targetSide) {
    ScopedThreadTime timed;
    auto out = std::make_unique<PreparedLand>();
    out->terrain = terrain;
    do {
        const uint32_t samples = terrain->samples;
        if (samples < 2 || terrain->cellSize <= 0 || terrain->heights.size() < size_t(samples) * samples) {
            out->why = "the terrain heights are not complete";
            break;
        }
        // Coarse grid: every 'step'-th sample, the last column and row pinned to the map edge.
        const uint32_t step = std::max(1u, (samples - 1 + targetSide - 1) / targetSide);
        const uint32_t n = (samples - 1 + step - 1) / step + 1;
        const auto fineIndex = [&](uint32_t i) { return std::min(i * step, samples - 1); };

        // Lowest fine height within one coarse step of each coarse vertex (columns, then rows).
        std::vector<float> partial(size_t(samples) * n), level0(size_t(n) * n);
        const float* fine = terrain->heights.data();
        forRange(samples, [&](uint32_t begin, uint32_t end) {
            for (uint32_t row = begin; row < end; ++row) {
                for (uint32_t j = 0; j < n; ++j) {
                    const uint32_t c = fineIndex(j), lo = c > step ? c - step : 0, hi = std::min(samples - 1, c + step);
                    float m = fine[size_t(row) * samples + lo];
                    for (uint32_t k = lo + 1; k <= hi; ++k) m = std::min(m, fine[size_t(row) * samples + k]);
                    partial[size_t(row) * n + j] = m;
                }
            }
        });
        forRange(n, [&](uint32_t begin, uint32_t end) {
            for (uint32_t i = begin; i < end; ++i) {
                const uint32_t r = fineIndex(i), lo = r > step ? r - step : 0, hi = std::min(samples - 1, r + step);
                for (uint32_t j = 0; j < n; ++j) {
                    float m = partial[size_t(lo) * n + j];
                    for (uint32_t k = lo + 1; k <= hi; ++k) m = std::min(m, partial[size_t(k) * n + j]);
                    level0[size_t(i) * n + j] = m - kBelowGround;
                }
            }
        });
        partial = std::vector<float>();

        // Coarser levels: lowest level-0 height within one of their own steps.
        std::vector<float> heights[kLandLods];
        heights[0] = std::move(level0);
        std::vector<float> scratch;
        for (uint32_t l = 1; l < kLandLods; ++l) {
            minAlong(heights[0], scratch, n, 1u << l, false);
            minAlong(scratch, heights[l], n, 1u << l, true);
        }

        const float cell = terrain->cellSize;
        const auto position = [&](uint32_t i, uint32_t j, float h, float p[3]) {
            p[0] = static_cast<float>(fineIndex(j)) * cell;   // east
            p[1] = h;                                           // up
            p[2] = static_cast<float>(fineIndex(i)) * cell;   // north
        };
        const auto normalAt = [&](uint32_t i, uint32_t j, int8_t nrm[4]) {
            const std::vector<float>& h = heights[0];
            const uint32_t i0 = i ? i - 1 : 0, i1 = std::min(n - 1, i + 1), j0 = j ? j - 1 : 0, j1 = std::min(n - 1, j + 1);
            const float dx = static_cast<float>(fineIndex(j1) - fineIndex(j0)) * cell, dz = static_cast<float>(fineIndex(i1) - fineIndex(i0)) * cell;
            float v[3] = {dx > 0 ? -(h[size_t(i) * n + j1] - h[size_t(i) * n + j0]) / dx : 0.0f, 1.0f,
                          dz > 0 ? -(h[size_t(i1) * n + j] - h[size_t(i0) * n + j]) / dz : 0.0f};
            const float len = std::sqrt(v[0] * v[0] + 1.0f + v[2] * v[2]);
            for (int a = 0; a < 3; ++a) nrm[a] = static_cast<int8_t>(std::lround(v[a] / len * 127.0f));
            nrm[3] = 0;
        };

        const uint32_t tilesPerSide = (n - 1 + kTileQuads - 1) / kTileQuads;
        std::vector<LandVertex> vertices;
        std::vector<uint32_t> indices;
        out->tiles.reserve(size_t(tilesPerSide) * tilesPerSide);
        for (uint32_t ti = 0; ti < tilesPerSide; ++ti) {
            for (uint32_t tj = 0; tj < tilesPerSide; ++tj) {
                PreparedLand::Tile tile = {};
                const uint32_t i0 = ti * kTileQuads, j0 = tj * kTileQuads;
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                for (uint32_t l = 0; l < kLandLods; ++l) {
                    const uint32_t stride = 1u << l, side = kTileQuads / stride + 1;
                    const uint32_t base = static_cast<uint32_t>(vertices.size());
                    float lowest = 1e30f, highest = -1e30f, error = 0;
                    for (uint32_t a = 0; a < side; ++a) {
                        for (uint32_t b = 0; b < side; ++b) {
                            const uint32_t i = std::min(n - 1, i0 + a * stride), j = std::min(n - 1, j0 + b * stride);
                            LandVertex v;
                            const float h = heights[l][size_t(i) * n + j];
                            position(i, j, h, v.pos);
                            normalAt(i, j, v.normal);
                            vertices.push_back(v);
                            lowest = std::min(lowest, h);
                            highest = std::max(highest, h);
                            error = std::max(error, heights[0][size_t(i) * n + j] - h);
                            for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], v.pos[c]); hi[c] = std::max(hi[c], v.pos[c]); }
                        }
                    }
                    tile.firstIndex[l] = static_cast<uint32_t>(indices.size());
                    const auto quad = [&](uint32_t p, uint32_t q, uint32_t r, uint32_t s) {
                        indices.insert(indices.end(), {p, q, r, q, s, r});
                    };
                    for (uint32_t a = 0; a + 1 < side; ++a) {
                        for (uint32_t b = 0; b + 1 < side; ++b) {
                            const uint32_t p = base + a * side + b;
                            quad(p, p + 1, p + side, p + side + 1);
                        }
                    }
                    // Skirt: a copy of each rim vertex, dropped by the tile's own height range.
                    const float drop = (highest - lowest) + 1.0f;
                    const auto skirt = [&](uint32_t first, uint32_t stepBy) {
                        const uint32_t skirtBase = static_cast<uint32_t>(vertices.size());
                        for (uint32_t k = 0; k < side; ++k) {
                            LandVertex v = vertices[first + k * stepBy];
                            v.pos[1] -= drop;
                            vertices.push_back(v);
                        }
                        for (uint32_t k = 0; k + 1 < side; ++k) {
                            quad(first + k * stepBy, first + (k + 1) * stepBy, skirtBase + k, skirtBase + k + 1);
                        }
                        lo[1] = std::min(lo[1], lowest - drop);
                    };
                    skirt(base, 1);                          // south rim
                    skirt(base + (side - 1) * side, 1);      // north rim
                    skirt(base, side);                       // west rim
                    skirt(base + side - 1, side);            // east rim
                    tile.indexCount[l] = static_cast<uint32_t>(indices.size()) - tile.firstIndex[l];
                    tile.error[l] = error;
                }
                float r2 = 0;
                for (int c = 0; c < 3; ++c) {
                    tile.sphere[c] = 0.5f * (lo[c] + hi[c]);
                    r2 += 0.25f * (hi[c] - lo[c]) * (hi[c] - lo[c]);
                }
                tile.sphere[3] = std::sqrt(r2);
                out->tiles.push_back(tile);
            }
        }

        out->vertexBytes = vertices.size() * sizeof(LandVertex);
        out->indexBytes = indices.size() * sizeof(uint32_t);
        if (!self->gpu_->createBuffer(out->vertexBytes + out->indexBytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ,
                                      D3D12_HEAP_TYPE_UPLOAD, L"rtg land upload", out->upload)) { out->why = "out of upload memory"; break; }
        void* mapped = nullptr;
        const D3D12_RANGE none = {0, 0};
        if (FAILED(out->upload.res()->Map(0, &none, &mapped))) { out->why = "upload buffer could not be mapped"; break; }
        std::memcpy(mapped, vertices.data(), out->vertexBytes);
        std::memcpy(static_cast<uint8_t*>(mapped) + out->vertexBytes, indices.data(), out->indexBytes);
        out->upload.res()->Unmap(0, nullptr);
        RTG_LOGI("render", "land to the map edge: %u x %u tiles, every %u. height sample, %.1f MB",
                 tilesPerSide, tilesPerSide, step, static_cast<double>(out->vertexBytes + out->indexBytes) / (1024.0 * 1024.0));
    } while (false);
    std::lock_guard<std::mutex> lock(self->mu_);
    self->finishedLand_ = std::move(out);
}

// Render thread, inside update(), under mu_.
void Scene::updateLandLocked() {
    const int level = fxLevel(Fx::TerrainToEdge);
    if (level <= 0) return;   // what is built stays; it is simply not drawn (see appendLand)
    std::unique_ptr<PreparedLand> p;
    if (finishedLand_) {
        p = std::move(finishedLand_);
        landBuilding_ = false;
        if (p->terrain != mapDb().terrain()) {
            p.reset();   // the map changed while this was being built: it is never put on the GPU
        } else if (p->why) {
            RTG_LOGW("render", "land to the map edge not built: %s", p->why);
            landFailedFor_ = p->terrain;
            return;
        }
    }
    if (p) {
        auto page = std::make_unique<Table>();
        if (!page->init(*gpu_, 4, p->vertexBytes, true, L"rtg land vertices")) {
            RTG_LOGW("render", "land to the map edge not built: out of video memory");
            landFailedFor_ = p->terrain;
            return;
        }
        const uint64_t vertexOffset = page->append(p->vertexBytes);
        page->write(vertexOffset, p->upload.res(), 0, p->vertexBytes);
        // The index pool only grows, so the last map's range is used again when the new one fits in it.
        if (p->indexBytes > landIndexBytes_) {
            landIndexOffset_ = indices_.append(p->indexBytes);
            landIndexBytes_ = p->indexBytes;
        }
        const uint64_t indexOffset = landIndexOffset_;
        indices_.write(indexOffset, p->upload.res(), p->vertexBytes, p->indexBytes);

        MaterialDesc land;
        land.family = FamilyTerrain;
        land.familyKnown = true;
        std::memcpy(land.baseColor, kLandColour, sizeof(kLandColour));
        GpuPart part = {};
        part.vbSrv = page->srv();
        part.vertexOffset = static_cast<uint32_t>(vertexOffset);
        part.stride = sizeof(LandVertex);
        part.material = materialForLocked(land);
        part.position = {0, VfFloat3};
        part.normal = {12, VfSnorm8x4};
        const uint32_t partIndex = parts_.count();
        parts_.writeData(*ring_, parts_.append(sizeof(GpuPart)), &part, sizeof(GpuPart));
        landPage_ = std::move(page);

        const uint32_t indexBase = static_cast<uint32_t>(indexOffset / 4);
        const uint32_t clusterBase = clusters_.count();
        std::vector<GpuCluster> clusters(p->tiles.size() * kLandLods);
        landModels_.clear();
        landModels_.reserve(p->tiles.size());
        for (size_t t = 0; t < p->tiles.size(); ++t) {
            const PreparedLand::Tile& tile = p->tiles[t];
            std::vector<std::vector<LodInfo>> levels;
            std::vector<float> errors;
            for (uint32_t l = 0; l < kLandLods; ++l) {
                GpuCluster& c = clusters[t * kLandLods + l];
                std::memcpy(c.sphere, tile.sphere, sizeof(c.sphere));
                c.firstIndex = indexBase + tile.firstIndex[l];
                c.indexCount = tile.indexCount[l];
                c.part = partIndex;
                c.pad = 0;
                LodInfo info;
                info.firstCluster = clusterBase + static_cast<uint32_t>(t * kLandLods + l);
                info.clusterCount = 1;
                info.error = tile.error[l];
                levels.push_back({info});
                errors.push_back(tile.error[l]);
            }
            const uint32_t slot = newModelSlotLocked(0);
            writeModelLocked(slot, tile.sphere, levels, errors);
            landModels_.push_back(slot);
        }
        const uint64_t clusterBytes = clusters.size() * sizeof(GpuCluster);
        clusters_.writeData(*ring_, clusters_.append(clusterBytes), clusters.data(), clusterBytes);
        gpu_->retire(p->upload.alloc);   // the queued copies read it this frame
        geometryBytes_ += p->vertexBytes + p->indexBytes;
        landMaterial_ = part.material;
        landFor_ = p->terrain;
        return;
    }
    if (landBuilding_) return;
    // A new map (or the first complete set of heights) starts a build, and the land of the map left
    // behind goes: its tiles are no longer drawn and its vertices are given back once no frame uses them.
    std::shared_ptr<const TerrainInfo> terrain = mapDb().terrain();
    if (terrain == landFor_) return;
    if (landFor_) {
        landModels_.clear();
        landFor_.reset();
        if (landPage_) {
            geometryBytes_ -= std::min(geometryBytes_, landPage_->bytes());
            landPage_->retire();
            landPage_.reset();
        }
    }
    if (!terrain || terrain == landFailedFor_) return;
    landBuilding_ = true;
    const uint32_t targetSide = level >= 2 ? 1024u : 512u;
    Scene* self = this;
    jobs::run([self, terrain, targetSide] { prepareLandJob(self, terrain, targetSide); }, loads_, jobs::Priority::Background);
}

void Scene::appendLand(MovingFrame& frame) const {
    if (fxLevel(Fx::TerrainToEdge) <= 0) return;
    std::lock_guard<std::mutex> lock(mu_);
    // The tiles are in map space and never move: the frame's static offset places them, as for map objects.
    for (uint32_t model : landModels_) {
        MovingItem item;
        item.model = model;
        item.material = landMaterial_;
        item.flags = kInstStaticSpace;
        item.hasPrev = true;
        frame.items.push_back(item);
    }
}

}  // namespace rtg::render
