// Package 5: meshes, detail levels and textures captured from Arma's own draws, cached on this PC.
// Never shared between PCs and never filled from encrypted (EBO) content.
#pragma once
#include "core/types.h"
#include <vector>
#include <string>
#include <memory>

namespace rtg {

struct DrawRecord;   // capture/frame_data.h
struct MaterialRecord;
struct ModelRecord;

struct MeshLod { uint32_t firstIndex = 0, indexCount = 0; float error = 0; };
struct MeshData {
    MeshKey key = 0;
    uint32_t vertexStride = 0;
    std::vector<uint8_t> vertices;      // Arma's vertex format, described by layout
    std::vector<uint32_t> indices;
    std::vector<MeshLod> lods;          // Arma's own LODs when captured, else generated (meshoptimizer)
    // Meshlets of LOD 0 for GPU culling, 64 verts / 124 tris, packed as:
    //   [0] meshlet count N   [1] vertex-index count V   [2] triangle byte count T
    //   [3 .. 3+4N)           per meshlet: vertexOffset, triangleOffset (bytes), vertexCount, triangleCount
    //   [3+4N .. 3+4N+V)      meshlet vertex indices (into this mesh's vertices)
    //   then T bytes          local triangle corners, 3 bytes per triangle, packed little-endian into uint32s
    // Empty = not built.
    std::vector<uint32_t> clusterOffsets;
    float boundsCenter[3] = {}, boundsRadius = 0;   // radius 0 = position layout unknown: do not cull by bounds
    uint32_t inputLayoutId = 0;
    MaterialKey material = 0;
};
// pixels: every mip, largest first, rows tightly packed (block rows for BC formats), exactly as captured.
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

    // --- added by assets/ (package 5) ---
    AssetCache();
    ~AssetCache();
    AssetCache(const AssetCache&) = delete;
    AssetCache& operator=(const AssetCache&) = delete;
    // mesh()/texture() load from disk on first use, so call them from a worker; these never touch the disk.
    bool meshLoaded(MeshKey k) const;
    bool textureLoaded(TextureKey k) const;
    bool hasMesh(MeshKey k) const;                     // in memory or on disk
    bool hasTexture(TextureKey k) const;
    // Frees the in-memory copy once it is on disk (after the GPU upload). The caller must hold no pointer to it.
    void unloadMesh(MeshKey k);
    void unloadTexture(TextureKey k);
    void storeMaterial(const MaterialRecord& m);
    const MaterialRecord* material(MaterialKey k) const;
    // What the capture trial learned about one model: its pieces, and which distance steps drew each.
    void bindModelRecord(ModelRecord&& r);      // also does bindModel() and tells the map database
    const ModelRecord* model(const std::string& modelPath) const;
    // A trial that captured nothing: the model leaves the queue and is not asked for again on this PC
    // (until the cache index is deleted).
    void markModelFailed(const std::string& modelPath);
    void flushNow();                                   // flush() on the calling thread (exit)
    std::wstring folder() const;
    struct Stats { size_t models = 0, meshes = 0, textures = 0, materials = 0, pending = 0, failed = 0, refusedEncrypted = 0; uint64_t bytesOnDisk = 0; };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Which textures and shaders a captured piece was drawn with. key = hash of the other fields.
struct MaterialRecord {
    MaterialKey key = 0;
    ShaderKey vs = 0, ps = 0;
    uint32_t inputLayoutId = 0;
    TextureKey textures[16] = {};   // PS slots t0..t15 as bound in the trial; 0 = empty or not capturable
};
MaterialKey materialKeyOf(const MaterialRecord& m);

// One captured draw range of a model. stepMask bit i = drawn at trial distance step i (0 = farthest),
// so pieces seen only far away are Arma's own lower LODs. passKind is the PassKind of the pass that drew
// it (Unknown until shader_table.json names the shaders): shadow-pass pieces are Arma's shadow LODs.
struct ModelPiece {
    MeshKey mesh = 0;
    MaterialKey material = 0;
    uint32_t stepMask = 0;
    uint32_t triangles = 0;
    uint32_t passKind = 0;
};
struct ModelRecord {
    std::string path;
    std::vector<ModelPiece> pieces;
    uint32_t steps = 0;             // distance steps in the trial
    bool armaLodsSeen = false;      // false = one set of pieces at every distance; LODs were generated instead
};

// The key a captured mesh is stored under, from the content keys of its buffers and the draw range.
// capture/ and render/ can compute it from a DrawRecord to find the cached mesh for a live draw.
// Buffer content keys are the hooks' own: hash64 over the whole buffer (ByteWidth bytes), seed 0, with bit 0 set.
// Texture keys are the hooks' too (top mip, hook/registry.h hashTextureLevel), so they equal DrawRecord::srvKey.
MeshKey meshKeyFor(Hash64 vbContentKey, Hash64 ibContentKey, uint32_t vbOffset, uint32_t vertexStride,
                   uint32_t startIndex, uint32_t indexCount, int32_t baseVertex);
MeshKey meshKeyForDraw(const DrawRecord& d);   // 0 when the draw's buffers have no content key

// True for model paths that belong to encrypted (EBO) addons; such models are never requested, captured or cached.
// A fixed list of Creator DLC prefixes plus <profile>/rtg_renderer/ebo_blocklist.txt (one prefix per line).
// The list cannot be complete: see docs/TESTING_C.md "Encrypted content".
// Textures have no path: a texture counts as encrypted when the model it was captured with does.
bool isEncryptedModelPath(const std::string& modelPath);
void loadEncryptedBlocklist(const std::wstring& file);

// The capture trial (DLL side). SQF drives it with "assetNext" / "assetBegin" / "assetEnd".
namespace assets {
// Registers the hook listener. Call once, before hook::install().
void installTrialListener();
// "assetNext": the next model waiting for a trial, or "" (none waiting, or a trial is still being processed).
std::string trialNext();
// "assetBegin": the first call for a model starts the baseline (the model must NOT be on screen yet);
// each later call for the same model starts the next distance step (far to near, at most 8).
// False = refused (encrypted model, another trial running, renderer off).
bool trialBegin(const std::string& modelPath);
// "assetEnd": stops recording; copies, readback and processing then run over the next frames and on workers.
void trialEnd(const std::string& modelPath);
// For "shutdown": drops every D3D reference a running trial holds. Call before the hooks come out.
void trialAbort();
bool trialBusy();
// JSON of the last finished trial's measurements (the four things the trial must prove), for "status".
std::string trialStatusJson();
}  // namespace assets
AssetCache& assetCache();

}  // namespace rtg
