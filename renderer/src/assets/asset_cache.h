// Package 5: meshes, detail levels and textures captured from Arma's own draws, cached on this PC.
// Never shared between PCs and never filled from encrypted (EBO) content.
#pragma once
#include "core/types.h"
#include <vector>
#include <string>

namespace rtg {

struct MeshLod { uint32_t firstIndex = 0, indexCount = 0; float error = 0; };
struct MeshData {
    MeshKey key = 0;
    uint32_t vertexStride = 0;
    std::vector<uint8_t> vertices;      // Arma's vertex format, described by layout
    std::vector<uint32_t> indices;
    std::vector<MeshLod> lods;          // Arma's own LODs when captured, else generated (meshoptimizer)
    std::vector<uint32_t> clusterOffsets;   // meshlets for GPU culling, 64 verts / 124 tris
    float boundsCenter[3] = {}, boundsRadius = 0;
    uint32_t inputLayoutId = 0;
    MaterialKey material = 0;
};
struct TextureData { TextureKey key = 0; uint32_t width = 0, height = 0, mips = 0, format = 0; std::vector<uint8_t> pixels; };

class AssetCache {
public:
    bool open(const std::wstring& folder);
    // Associates a model path with the meshes captured while only that model was on screen (capture trial).
    void bindModel(const std::string& modelPath, const std::vector<MeshKey>& meshes);
    const std::vector<MeshKey>* meshesForModel(const std::string& modelPath) const;
    // Called from capture with GPU data read back on a worker thread.
    void storeMesh(MeshData&& m);
    void storeTexture(TextureData&& t);
    const MeshData* mesh(MeshKey k) const;
    const TextureData* texture(TextureKey k) const;
    bool hasModel(const std::string& modelPath) const;
    void requestModel(const std::string& modelPath);   // queued for the SQF capture trial
    std::vector<std::string> pendingModels(size_t max);
    void flush();                                      // write new entries to disk on a worker
};
AssetCache& assetCache();

}  // namespace rtg
