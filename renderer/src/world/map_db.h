// Package 4: every static map object, with terrain and roads, kept per map version.
// Filled from SQF in batches (ext command "mapBatch"), cached to <profile>/rtg_renderer/cache/<world>_<hash>.mapdb.
#pragma once
#include "core/types.h"
#include <vector>
#include <string>
#include <functional>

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

struct TerrainInfo { std::string world; float cellSize = 0; uint32_t samples = 0; std::vector<float> heights; /* row-major, south to north */ };

class MapDb {
public:
    bool open(const std::string& world, const std::string& version);   // loads the cache if present
    bool complete() const;
    void addBatch(const std::vector<MapObject>& objs);
    void setTerrain(TerrainInfo t);
    void markChanged(uint64_t armaId, uint32_t flags);                // destroyed / hidden / restored
    void addObject(const MapObject& o);
    bool save();
    size_t size() const;
    void forEachInBox(double minX, double minY, double maxX, double maxY, const std::function<void(const MapObject&)>& fn) const;
    uint64_t changeCounter() const;   // bumps on every edit; renderer uploads changes only
    void changesSince(uint64_t counter, std::vector<uint32_t>& ids) const;
    const MapObject& object(uint32_t id) const;
};
MapDb& mapDb();

}  // namespace rtg
