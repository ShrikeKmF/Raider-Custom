// Package 4: every static map object, with terrain and roads, kept per map version.
// Filled from SQF in batches (ext command "mapBatch"), cached to <profile>/rtg_renderer/cache/<world>_<hash>.mapdb.
#pragma once
#include "core/types.h"
#include <vector>
#include <string>
#include <functional>
#include <memory>

namespace rtg {

struct MapObject {
    uint32_t id = 0;                // our index; stable within a cache file
    uint64_t armaId = 0;            // netId-free identity: hash of model path + position rounded to 1 cm
    std::string modelPath;          // getModelInfo select 1, lower case
    WorldPos pos;                   // getPosWorld
    float3 dirVec, upVec;           // vectorDir / vectorUp
    float scale = 1;
    uint32_t flags = 0;             // MapObjectFlags
    MeshKey mesh = 0;               // filled once the asset cache knows the model (0 = not yet)
};
enum MapObjectFlags : uint32_t { MapHidden = 1, MapDestroyed = 2, MapAdded = 4, MapVegetation = 8, MapBuilding = 16, MapRock = 32 };

// Identity of a map object without a netId: lower-case model path + position rounded to 1 cm.
// SQF sends the same model path and getPosWorld for "mapBatch" and "mapChange", so both sides agree.
uint64_t makeArmaId(const std::string& modelPathLower, const WorldPos& pos);
// Lower case, forward slashes turned into backslashes, leading backslash dropped: the one spelling used for every model path key.
std::string normaliseModelPath(const std::string& path);

struct TerrainInfo { std::string world; float cellSize = 0; uint32_t samples = 0; std::vector<float> heights; /* row-major, south to north */ };

class MapDb {
public:
    bool open(const std::string& world, const std::string& version);   // loads the cache if present
    bool complete() const;
    // Objects whose model path is encrypted content (isEncryptedModelPath) are dropped: never stored, never cached.
    void addBatch(const std::vector<MapObject>& objs);
    void setTerrain(TerrainInfo t);
    void markChanged(uint64_t armaId, uint32_t flags);                // destroyed / hidden / restored
    void addObject(const MapObject& o);
    bool save();
    size_t size() const;
    // fn runs under the reader lock: it may call the other read functions, never one that edits (deadlock).
    void forEachInBox(double minX, double minY, double maxX, double maxY, const std::function<void(const MapObject&)>& fn) const;
    uint64_t changeCounter() const;   // bumps on every edit; renderer uploads changes only
    void changesSince(uint64_t counter, std::vector<uint32_t>& ids) const;
    // The reference is to a per-thread copy: valid until the same thread calls object() again.
    const MapObject& object(uint32_t id) const;

    // --- added by world/ (package 4) ---
    MapDb();
    ~MapDb();
    MapDb(const MapDb&) = delete;
    MapDb& operator=(const MapDb&) = delete;
    // Where <world>_<hash>.mapdb files live (<profile>/rtg_renderer/cache). Call before open().
    // If never called, the parent of the asset cache folder is used; with neither, nothing is cached.
    void setCacheFolder(const std::wstring& folder);
    // Terrain heights arrive in chunks (ext command "terrain"): rows firstRow.. of a samples x samples grid.
    void setTerrainRows(float cellSize, uint32_t samples, uint32_t firstRow, const std::vector<float>& heights);
    // The same for any run of samples: firstIndex = row * samples + column. One row of a large terrain
    // (4096 samples) does not fit a 10 kB "terrain" call, so SQF sends runs of about 1000 samples.
    void setTerrainSpan(float cellSize, uint32_t samples, uint64_t firstIndex, const std::vector<float>& heights);
    std::shared_ptr<const TerrainInfo> terrain() const;      // null until every row has arrived
    bool heightAt(double x, double y, float& outZ) const;     // bilinear; false outside the map or without terrain
    // "mapChange" in one call: finds the object by model + position; unknown + MapAdded adds it.
    // Returns false when the object is unknown and not an addition.
    bool applyChange(const std::string& modelPath, const WorldPos& pos, uint32_t flags);
    // Models are stored once; objects refer to them by index (cheap grouping for instancing).
    uint32_t modelCount() const;
    std::string modelPath(uint32_t modelIndex) const;
    uint32_t modelIndexOf(uint32_t objectId) const;
    uint32_t modelUseCount(uint32_t modelIndex) const;
    // Called by the asset cache when a capture trial has bound a model: fills MapObject::mesh for its objects.
    void setModelMesh(const std::string& modelPath, MeshKey mesh);
    // Queues every model the asset cache doesn't know, most used first (drives "assetNext").
    void requestMissingModels(size_t maxModels);
    bool saveNow();                                           // like save() but on the calling thread (exit)
    // Counters for "status" and the package 4 test.
    struct Stats { size_t objects = 0, models = 0, cells = 0, hidden = 0, destroyed = 0, added = 0, encryptedDropped = 0; bool fromCache = false, complete = false, terrain = false; };
    Stats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
MapDb& mapDb();

}  // namespace rtg
