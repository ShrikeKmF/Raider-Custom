// What the GPU knows about the world: geometry, models, materials, textures and the static map
// objects. Geometry and textures come from the asset cache (captured from Arma's own draws) and
// are prepared on job workers; the render thread only queues the copies.
#pragma once
#include "render/gpu.h"
#include "render/shader_fields.h"
#include "assets/asset_cache.h"
#include "core/jobs.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rtg::render {

// What a material is made from. Texture keys are content keys from the capture (0 = none).
}  // namespace rtg::render
namespace rtg { struct TerrainInfo; }
namespace rtg::render {
struct MovingFrame;

struct MaterialDesc {
    ShaderKey ps = 0;
    MaterialFamily family = FamilyPlain;
    bool familyKnown = false;
    TextureKey albedo = 0, normal = 0, specular = 0, extra0 = 0, extra1 = 0;
    bool normalInAG = false;
    float alphaRef = 0.5f;
    float baseColor[4] = {1, 1, 1, 1};
    float specColor[4] = {0.04f, 0.04f, 0.04f, 32.0f};
};

// Fills the texture part of a MaterialDesc from the PS entry of the table and the bound textures.
void describeTextures(const ShaderInfo* ps, const TextureKey* srvKeys, MaterialDesc& out);

struct SceneCounts {
    uint32_t staticObjects = 0;        // map objects uploaded as instances
    uint32_t staticModelsUsed = 0;     // models the map uses
    uint32_t staticModelsReady = 0;
    uint32_t meshesLoading = 0, texturesLoading = 0;
    uint32_t meshesFailed = 0;         // not in the cache, or vertex layout not in the table
    uint32_t unknownMaterials = 0;     // materials drawn with the plain fallback
    uint64_t geometryBytes = 0, textureBytes = 0;
    bool staticComplete = false;       // every map object uploaded and every model it uses ready
};

class Scene {
public:
    Scene();
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    bool init(Gpu& gpu);
    void shutdown();

    // Render thread, start of frame: takes finished loads, follows the map database.
    void update(UploadRing& ring);
    // Render thread, on the frame's first list: every queued copy.
    bool flush(ID3D12GraphicsCommandList* cmd);

    // --- thread safe; called from jobs while the frame is built ---
    // Model made of one cached mesh, for captured draws. kNone when it cannot be drawn; 'loading'
    // says it will be once its data has arrived.
    // uvRows (8 floats, may be null): the draw's texture-coordinate rows; the first ones seen for a mesh are kept.
    // secondUv: the rows are for the mesh's second texture coordinate, which is then the one drawn with.
    // Adds the far land's tiles to the frame's instances (after motion tracking: they never move).
    void appendLand(MovingFrame& frame) const;
    uint32_t modelForMesh(MeshKey mesh, ShaderKey vs, bool& loading, const float* uvRows = nullptr, bool secondUv = false);
    uint32_t materialFor(const MaterialDesc& desc);
    // Index range of LOD 0 and the first cluster of a single-mesh model (captured effect draws).
    bool wholeMesh(uint32_t model, uint32_t& firstIndex, uint32_t& indexCount, uint32_t& firstCluster, float sphere[4]) const;
    // True when this mesh at this map-space position is a static map object we already draw.
    // 'world' is the captured transform in map space, used to check our own static transforms.
    bool coveredByStatic(MeshKey mesh, const Mat34& world);
    // False when captured draws disagreed with the transforms we build for map objects.
    bool staticTransformsTrusted() const;

    SceneCounts counts() const;
    uint32_t staticInstanceCount() const { return staticUploaded_; }
    void fillTableIndices(FrameConstants& fc) const;
    ID3D12Resource* indexBuffer() const { return indices_.res(); }
    D3D12_INDEX_BUFFER_VIEW indexView() const;

private:
    struct LodInfo { uint32_t firstCluster = 0, clusterCount = 0; float error = 0; };
    struct MeshEntry {
        enum State { Loading, Ready, Failed } state = Loading;
        ShaderKey vs = 0;
        uint32_t partIndex = kNone;
        GpuPart part = {};
        bool secondUv = false;                // draw with the second texture coordinate (set with the uv rows)
        std::vector<LodInfo> lods;
        float sphere[4] = {};
        uint32_t lod0FirstIndex = 0, lod0IndexCount = 0;
        uint32_t soloModel = kNone;           // single-mesh model slot, made on first use
        std::vector<uint32_t> staticModels;   // map models that contain this mesh
    };
    struct Prepared;                          // a mesh ready for the GPU (scene.cpp)
    static constexpr uint32_t kLandLods = 4;  // strides 1, 2, 4, 8
    struct PreparedLand {                     // the far land mesh ready for the GPU (terrain.cpp)
        std::shared_ptr<const TerrainInfo> terrain;
        Buffer upload;
        uint64_t vertexBytes = 0, indexBytes = 0;
        struct Tile {
            float sphere[4];
            uint32_t firstIndex[kLandLods], indexCount[kLandLods];
            float error[kLandLods];
        };
        std::vector<Tile> tiles;
        const char* why = nullptr;
    };
    struct PreparedTexture;
    struct TextureEntry { uint32_t srv = kNone; };
    struct StaticModel {
        std::string path;
        uint32_t gpuModel = kNone;
        enum State { NoRecord, WaitingForMeshes, Ready, Failed } state = NoRecord;
        std::vector<MeshKey> pieces;
        std::vector<uint32_t> pieceSteps;
        uint32_t steps = 0;
        bool armaLods = false;
        uint32_t uses = 0;
    };

    MeshEntry* requestMeshLocked(MeshKey mesh, ShaderKey vs);
    uint32_t materialForLocked(const MaterialDesc& desc);
    uint32_t textureSlotLocked(TextureKey key);
    uint32_t newModelSlotLocked(MeshKey soloMesh);
    void writeModelLocked(uint32_t slot, const float sphere[4], const std::vector<std::vector<LodInfo>>& levels,
                          const std::vector<float>& errors);
    void writeSoloModelLocked(const MeshEntry& e);
    void integrateLoadsLocked();
    void followMap();
    void pollStaticModelsLocked();
    void tryFinishStaticModelLocked(StaticModel& m);
    void buildStaticInstances(uint32_t first, uint32_t count, GpuInstance* out) const;
    static void prepareMeshJob(Scene* self, MeshKey key, ShaderKey vs);
    static void prepareLandJob(Scene* self, std::shared_ptr<const TerrainInfo> terrain, uint32_t targetSide);
    void updateLandLocked();
    static void prepareTextureJob(Scene* self, TextureKey key);

    Gpu* gpu_ = nullptr;
    UploadRing* ring_ = nullptr;              // this frame's ring; set by update()
    jobs::Counter* loads_ = nullptr;

    mutable std::mutex mu_;
    std::unordered_map<MeshKey, MeshEntry> meshes_;
    std::unordered_map<Hash64, uint32_t> materialIndex_;
    std::unordered_map<TextureKey, TextureEntry> textures_;
    std::unordered_map<ShaderKey, bool> unknownLogged_;
    std::vector<MeshKey> modelMesh_;          // by model slot: the mesh of a single-mesh model, 0 for map models
    std::vector<std::unique_ptr<Prepared>> finishedMeshes_;
    std::vector<std::unique_ptr<PreparedTexture>> finishedTextures_, texturesToCopy_;
    uint32_t meshesLoading_ = 0, texturesLoading_ = 0, meshesFailed_ = 0, unknownMaterials_ = 0;
    uint64_t geometryBytes_ = 0, textureBytes_ = 0;
    ComPtr<D3D12MA::Allocation> whiteTexture_;
    uint32_t whiteSrv_ = kNone;
    bool whiteNeedsUpload_ = true;
    std::vector<ComPtr<D3D12MA::Allocation>> textureHold_;   // every texture, alive for the session

    // Static map objects.
    std::vector<StaticModel> staticModels_;
    std::unordered_map<std::string, uint32_t> staticModelByPath_;
    std::vector<uint32_t> dbModelToStatic_;
    uint32_t staticUploaded_ = 0;
    uint32_t staticPollCursor_ = 0;
    uint64_t mapChangeCounter_ = 0;
    std::vector<uint32_t> pendingChanges_;
    bool mapComplete_ = false;
    // Check of our static transforms against Arma's own draws of the same objects.
    uint32_t transformChecks_ = 0, transformMismatches_ = 0;
    std::unordered_map<Hash64, bool> coveredCache_;

    // GPU tables.
    Table models_, lods_, ranges_, clusters_, parts_, materials_, staticInstances_, indices_;
    std::vector<std::unique_ptr<Table>> vertexPages_;
    std::vector<uint64_t> vertexPageCapacity_;

    // Land to the map edge (fx.terrainToEdge, terrain.cpp).
    std::unique_ptr<PreparedLand> finishedLand_;
    std::shared_ptr<const TerrainInfo> landFor_, landFailedFor_;   // the heights the mesh was built from / could not be
    std::vector<uint32_t> landModels_;        // one model per tile
    uint32_t landMaterial_ = kNone;
    bool landBuilding_ = false;
    std::unique_ptr<Table> landPage_;         // the land's vertices; given back on map change
    uint64_t landIndexOffset_ = 0, landIndexBytes_ = 0;   // its range in the index pool, reused by the next map
};

}  // namespace rtg::render
