// Package 4: the map database. Writers are Arma's script thread (batches from SQF) and workers;
// the renderer reads from its own thread. Readers take a shared lock, which is uncontended except
// during the short moments a batch is being added.
#include "world/map_db.h"
#include "world/cache_file.h"
#include "assets/asset_cache.h"
#include "core/jobs.h"
#include "core/log.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>

namespace rtg {
namespace {

constexpr uint32_t kMagic = 0x4D475452;       // "RTGM"
constexpr uint32_t kFormatVersion = 1;
constexpr double kCellSize = 64.0;            // metres; a few hundred objects per cell in a dense town
constexpr uint32_t kMissionFlags = MapHidden | MapDestroyed | MapAdded;   // state of one mission, never cached
constexpr uint32_t kNoModel = UINT32_MAX;

// In-memory object: the model path is an index into the model table (a map has ~2 million objects
// and a few thousand models).
struct Rec {
    double x = 0, y = 0, z = 0;
    float3 dir, up;
    float scale = 1;
    uint32_t flags = 0;
    uint32_t model = kNoModel;
    uint64_t armaId = 0;
};

#pragma pack(push, 1)
struct DiskRec {
    double x, y, z;
    float dir[3], up[3];
    float scale;
    uint32_t flags;
    uint32_t model;
};
#pragma pack(pop)

struct Model {
    std::string path;
    MeshKey mesh = 0;
    uint32_t uses = 0;
};

uint64_t cellKey(double x, double y) {
    const int64_t cx = static_cast<int64_t>(std::floor(x / kCellSize));
    const int64_t cy = static_cast<int64_t>(std::floor(y / kCellSize));
    return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cy);
}

std::string safeFileStem(const std::string& world) {
    std::string out;
    for (char c : world) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        out.push_back(keep ? c : '_');
    }
    return out.empty() ? std::string("world") : out;
}

// Reader lock that may nest on one thread: a forEachInBox callback is allowed to call the other
// read functions (modelIndexOf, object, ...). Taking a shared lock twice on one thread can deadlock
// when a writer is waiting in between, so only the outermost reader really locks.
// One counter is enough because there is one database (mapDb()).
thread_local int tlsReadDepth = 0;
class ReadLock {
public:
    explicit ReadLock(std::shared_mutex& m) : m_(m), owns_(tlsReadDepth++ == 0) {
        if (owns_) m_.lock_shared();
    }
    ~ReadLock() {
        if (owns_) m_.unlock_shared();
        --tlsReadDepth;
    }
    ReadLock(const ReadLock&) = delete;
    ReadLock& operator=(const ReadLock&) = delete;
private:
    std::shared_mutex& m_;
    bool owns_;
};

double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

std::string normaliseModelPath(const std::string& path) {
    std::string out;
    out.reserve(path.size());
    for (char c : path) {
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (out.empty() && c == '\\') continue;
        out.push_back(c);
    }
    return out;
}

uint64_t makeArmaId(const std::string& modelPathLower, const WorldPos& pos) {
    const int64_t cm[3] = {std::llround(pos.x * 100.0), std::llround(pos.y * 100.0), std::llround(pos.z * 100.0)};
    return hash64(cm, sizeof(cm), hash64(modelPathLower.data(), modelPathLower.size()));
}

struct MapDb::Impl {
    mutable std::shared_mutex mu;
    std::wstring cacheFolder;
    std::string world, version;
    std::vector<Rec> objects;
    std::vector<Model> models;
    std::unordered_map<std::string, uint32_t> modelIndex;
    std::unordered_map<uint64_t, uint32_t> byArmaId;
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
    // Change log. Counter values 1..changeBase are "object id (counter-1) appeared"; after that
    // changeLog[i] is the object edited at counter changeBase+i+1. A freshly loaded or scanned map
    // therefore costs no log memory at all.
    uint64_t changeBase = 0;
    std::vector<uint32_t> changeLog;
    std::atomic<uint64_t> counter{0};
    std::shared_ptr<const TerrainInfo> terrain;
    // Terrain being assembled from "terrain" chunks.
    TerrainInfo terrainPending;
    std::vector<uint8_t> terrainSeen;     // one flag per sample: chunks may arrive twice or out of order
    uint64_t terrainSeenCount = 0;
    std::unordered_set<std::string> blockedModels;   // model paths refused as encrypted content
    size_t encryptedDropped = 0;
    bool scanDone = false;
    bool fromCache = false;
    std::atomic<bool> saveQueued{false};

    void resetLocked() {
        objects.clear(); models.clear(); modelIndex.clear(); byArmaId.clear(); grid.clear();
        changeBase = 0; changeLog.clear(); counter.store(0);
        terrain.reset(); terrainPending = {}; terrainSeen = {}; terrainSeenCount = 0;
        blockedModels.clear(); encryptedDropped = 0;
        scanDone = false; fromCache = false;
    }
    void noteChangeLocked(uint32_t id) {
        if (changeLog.empty() && id == changeBase) ++changeBase;
        else changeLog.push_back(id);
        counter.store(changeBase + changeLog.size(), std::memory_order_release);
    }
    uint32_t internModelLocked(const std::string& path) {
        auto it = modelIndex.find(path);
        if (it != modelIndex.end()) return it->second;
        const uint32_t idx = static_cast<uint32_t>(models.size());
        Model m;
        m.path = path;
        models.push_back(std::move(m));
        modelIndex.emplace(path, idx);
        return idx;
    }
    // Returns the new id, or UINT32_MAX when an object with the same identity is already stored
    // (scan tiles overlap, so SQF sends some objects twice).
    uint32_t insertLocked(const MapObject& o, uint32_t extraFlags) {
        const std::string path = normaliseModelPath(o.modelPath);
        // Objects of encrypted addons are not stored at all (so never cached either). The answer is
        // remembered per model path: a map has millions of objects and a few thousand models.
        if (modelIndex.find(path) == modelIndex.end()) {
            if (blockedModels.count(path)) { ++encryptedDropped; return UINT32_MAX; }
            if (isEncryptedModelPath(path)) { blockedModels.insert(path); ++encryptedDropped; return UINT32_MAX; }
        }
        const uint64_t armaId = makeArmaId(path, o.pos);
        if (byArmaId.find(armaId) != byArmaId.end()) return UINT32_MAX;
        Rec r;
        r.x = o.pos.x; r.y = o.pos.y; r.z = o.pos.z;
        r.dir = o.dirVec; r.up = o.upVec;
        r.scale = o.scale;
        r.flags = o.flags | extraFlags;
        r.model = internModelLocked(path);
        r.armaId = armaId;
        const uint32_t id = static_cast<uint32_t>(objects.size());
        objects.push_back(r);
        ++models[r.model].uses;
        byArmaId.emplace(armaId, id);
        grid[cellKey(r.x, r.y)].push_back(id);
        noteChangeLocked(id);
        return id;
    }
    void fillLocked(uint32_t id, MapObject& out) const {
        const Rec& r = objects[id];
        const Model& m = models[r.model];
        out.id = id;
        out.armaId = r.armaId;
        out.modelPath.assign(m.path);   // assign keeps the string's capacity: no allocation per object
        out.pos = {r.x, r.y, r.z};
        out.dirVec = r.dir;
        out.upVec = r.up;
        out.scale = r.scale;
        out.flags = r.flags;
        out.mesh = m.mesh;
    }
    bool completeLocked() const { return scanDone && terrain != nullptr; }

    std::wstring filePathLocked() const {
        std::wstring folder = cacheFolder;
        if (folder.empty()) {
            // Fallback: the asset cache lives in <cache>/assets, so its parent is our folder.
            const std::wstring assets = assetCache().folder();
            const size_t slash = assets.find_last_of(L"\\/");
            if (slash != std::wstring::npos) folder = assets.substr(0, slash);
        }
        if (folder.empty() || world.empty()) return {};
        char hex[24];
        snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash64(version.data(), version.size())));
        return folder + L"\\" + cachefile::widen(safeFileStem(world) + "_" + hex + ".mapdb");
    }

    // Serialises the map as the map itself is: mission state (hidden, destroyed, added) is left out,
    // because the next mission starts with every building standing.
    bool serialise(std::vector<uint8_t>& out, std::wstring& path) const {
        ReadLock lock(mu);
        if (!completeLocked()) return false;
        path = filePathLocked();
        if (path.empty()) return false;
        cachefile::Writer w;
        w.bytes.reserve(objects.size() * sizeof(DiskRec) + terrain->heights.size() * sizeof(float) + models.size() * 64 + 256);
        w.str(world);
        w.str(version);
        w.u32(static_cast<uint32_t>(models.size()));
        for (const Model& m : models) w.str(m.path);
        std::vector<DiskRec> recs;
        recs.reserve(objects.size());
        for (const Rec& r : objects) {
            if (r.flags & MapAdded) continue;
            DiskRec d;
            d.x = r.x; d.y = r.y; d.z = r.z;
            d.dir[0] = r.dir.x; d.dir[1] = r.dir.y; d.dir[2] = r.dir.z;
            d.up[0] = r.up.x; d.up[1] = r.up.y; d.up[2] = r.up.z;
            d.scale = r.scale;
            d.flags = r.flags & ~kMissionFlags;
            d.model = r.model;
            recs.push_back(d);
        }
        w.podVector(recs);
        w.f32(terrain->cellSize);
        w.u32(terrain->samples);
        w.podVector(terrain->heights);
        out = std::move(w.bytes);
        return true;
    }

    bool writeFile() {
        std::vector<uint8_t> payload;
        std::wstring path;
        if (!serialise(payload, path)) return false;
        const size_t slash = path.find_last_of(L'\\');
        if (!cachefile::ensureFolder(path.substr(0, slash))) return false;
        const double t0 = nowMs();
        const bool ok = cachefile::writeAtomic(path, kMagic, kFormatVersion, payload);
        RTG_LOGI("mapdb", "%s %s (%.1f MB, %.0f ms)", ok ? "saved" : "could not save", cachefile::logName(path).c_str(),
                 static_cast<double>(payload.size()) / 1048576.0, nowMs() - t0);
        return ok;
    }

    // Loads the cache file into this (already reset, exclusively locked) state.
    bool loadLocked() {
        const std::wstring path = filePathLocked();
        if (path.empty()) {
            RTG_LOGW("mapdb", "no cache folder set: the map will be scanned every session");
            return false;
        }
        std::vector<uint8_t> payload;
        if (!cachefile::read(path, kMagic, kFormatVersion, payload)) return false;
        cachefile::Reader r(payload.data(), payload.size());
        const std::string fileWorld = r.str();
        const std::string fileVersion = r.str();
        if (!r.ok() || fileWorld != world || fileVersion != version) return false;   // hash collision in the file name
        const uint32_t modelCount = r.u32();
        if (!r.ok() || modelCount > r.remaining() / 4) return false;
        // A prefix may have been added to the blocklist since the file was written: such models are
        // left out, with their objects (remap = kNoModel), and the file is written again without them.
        std::vector<uint32_t> remap(modelCount, kNoModel);
        for (uint32_t i = 0; i < modelCount && r.ok(); ++i) {
            Model m;
            m.path = r.str();
            if (!r.ok()) break;
            if (isEncryptedModelPath(m.path)) { blockedModels.insert(m.path); continue; }
            remap[i] = static_cast<uint32_t>(models.size());
            modelIndex.emplace(m.path, remap[i]);
            models.push_back(std::move(m));
        }
        std::vector<DiskRec> recs;
        r.podVector(recs);
        TerrainInfo t;
        t.world = world;
        t.cellSize = r.f32();
        t.samples = r.u32();
        r.podVector(t.heights);
        const bool terrainOk = t.samples > 0 && t.heights.size() == static_cast<size_t>(t.samples) * t.samples;
        if (!r.ok() || !terrainOk) return false;
        objects.reserve(recs.size());
        byArmaId.reserve(recs.size());
        for (const DiskRec& d : recs) {
            if (d.model >= modelCount) return false;
            const uint32_t model = remap[d.model];
            if (model == kNoModel) { ++encryptedDropped; continue; }
            Rec rec;
            rec.x = d.x; rec.y = d.y; rec.z = d.z;
            rec.dir = {d.dir[0], d.dir[1], d.dir[2]};
            rec.up = {d.up[0], d.up[1], d.up[2]};
            rec.scale = d.scale;
            rec.flags = d.flags;
            rec.model = model;
            rec.armaId = makeArmaId(models[model].path, {d.x, d.y, d.z});
            const uint32_t id = static_cast<uint32_t>(objects.size());
            objects.push_back(rec);
            ++models[model].uses;
            byArmaId.emplace(rec.armaId, id);
            grid[cellKey(rec.x, rec.y)].push_back(id);
        }
        changeBase = objects.size();
        counter.store(changeBase);
        terrain = std::make_shared<const TerrainInfo>(std::move(t));
        scanDone = true;
        fromCache = true;
        return true;
    }

    // A new mission on the same map: every building stands again and mission-added objects are gone.
    // Added objects keep their ids (ids are stable) and stay hidden.
    void clearMissionStateLocked() {
        for (uint32_t id = 0; id < objects.size(); ++id) {
            Rec& r = objects[id];
            if ((r.flags & kMissionFlags) == 0) continue;
            if (r.flags & MapAdded) {
                if (r.flags & MapHidden) continue;
                r.flags |= MapHidden;
            } else {
                r.flags &= ~kMissionFlags;
            }
            noteChangeLocked(id);
        }
    }

    // Asks the asset cache which models it already knows (a cache from an earlier session).
    void adoptKnownMeshesLocked() {
        for (Model& m : models) {
            if (m.mesh != 0) continue;
            const std::vector<MeshKey>* keys = assetCache().meshesForModel(m.path);
            if (keys && !keys->empty()) m.mesh = keys->front();
        }
    }
};

MapDb::MapDb() : impl_(std::make_unique<Impl>()) {}
MapDb::~MapDb() = default;

MapDb& mapDb() {
    static MapDb db;
    return db;
}

void MapDb::setCacheFolder(const std::wstring& folder) {
    std::unique_lock lock(impl_->mu);
    impl_->cacheFolder = folder;
    while (!impl_->cacheFolder.empty() && (impl_->cacheFolder.back() == L'\\' || impl_->cacheFolder.back() == L'/')) impl_->cacheFolder.pop_back();
}

bool MapDb::open(const std::string& world, const std::string& version) {
    const double t0 = nowMs();
    bool rewrite = false;
    {
        std::unique_lock lock(impl_->mu);
        bool sameMap = impl_->world == world && impl_->version == version && !impl_->world.empty();
        if (sameMap) {
            // The blocklist file is read again at each mission start: a model that is on it now means
            // what is in memory is stale, and the map is loaded again from the start.
            for (const Model& m : impl_->models) {
                if (isEncryptedModelPath(m.path)) { sameMap = false; break; }
            }
        }
        if (sameMap) {
            impl_->clearMissionStateLocked();
            return impl_->completeLocked();
        }
        impl_->resetLocked();
        impl_->world = world;
        impl_->version = version;
        if (!impl_->loadLocked()) {
            // A file that failed half-way may have left partial tables behind.
            impl_->resetLocked();
            RTG_LOGI("mapdb", "%s (%s): no usable cache, a scan is needed", world.c_str(), version.c_str());
            return false;
        }
        impl_->adoptKnownMeshesLocked();
        rewrite = impl_->encryptedDropped > 0;
        if (rewrite) RTG_LOGW("mapdb", "%zu cached objects left out: their models are encrypted content", impl_->encryptedDropped);
        RTG_LOGI("mapdb", "%s (%s): %zu objects, %zu models, terrain %u x %u from cache in %.0f ms", world.c_str(), version.c_str(),
                 impl_->objects.size(), impl_->models.size(), impl_->terrain->samples, impl_->terrain->samples, nowMs() - t0);
    }
    requestMissingModels(SIZE_MAX);
    if (rewrite) save();   // the cache file still holds the objects that were just left out
    return true;
}

bool MapDb::complete() const {
    ReadLock lock(impl_->mu);
    return impl_->completeLocked();
}

void MapDb::addBatch(const std::vector<MapObject>& objs) {
    std::unique_lock lock(impl_->mu);
    for (const MapObject& o : objs) impl_->insertLocked(o, 0);
}

void MapDb::addObject(const MapObject& o) {
    std::unique_lock lock(impl_->mu);
    impl_->insertLocked(o, MapAdded);
}

void MapDb::markChanged(uint64_t armaId, uint32_t flags) {
    std::unique_lock lock(impl_->mu);
    auto it = impl_->byArmaId.find(armaId);
    if (it == impl_->byArmaId.end()) return;
    Rec& r = impl_->objects[it->second];
    // Only the hidden/destroyed state changes; what kind of object it is stays.
    const uint32_t updated = (r.flags & ~(MapHidden | MapDestroyed)) | (flags & (MapHidden | MapDestroyed));
    if (updated == r.flags) return;
    r.flags = updated;
    impl_->noteChangeLocked(it->second);
}

bool MapDb::applyChange(const std::string& modelPath, const WorldPos& pos, uint32_t flags) {
    const std::string path = normaliseModelPath(modelPath);
    const uint64_t armaId = makeArmaId(path, pos);
    bool known = false;
    {
        ReadLock lock(impl_->mu);
        known = impl_->byArmaId.find(armaId) != impl_->byArmaId.end();
    }
    if (known) {
        markChanged(armaId, flags);
        return true;
    }
    if ((flags & MapAdded) == 0) return false;
    MapObject o;
    o.modelPath = path;
    o.pos = pos;
    o.dirVec = {0, 1, 0};
    o.upVec = {0, 0, 1};
    o.flags = flags & ~(MapHidden | MapDestroyed);
    addObject(o);
    return true;
}

void MapDb::setTerrain(TerrainInfo t) {
    if (t.samples == 0 || t.heights.size() != static_cast<size_t>(t.samples) * t.samples) {
        RTG_LOGW("mapdb", "terrain refused: %zu heights for %u x %u samples", t.heights.size(), t.samples, t.samples);
        return;
    }
    std::unique_lock lock(impl_->mu);
    if (t.world.empty()) t.world = impl_->world;
    impl_->terrain = std::make_shared<const TerrainInfo>(std::move(t));
}

void MapDb::setTerrainRows(float cellSize, uint32_t samples, uint32_t firstRow, const std::vector<float>& heights) {
    if (samples == 0 || heights.size() % samples != 0) {
        RTG_LOGW("mapdb", "terrain rows refused: %zu heights, %u samples", heights.size(), samples);
        return;
    }
    setTerrainSpan(cellSize, samples, static_cast<uint64_t>(firstRow) * samples, heights);
}

void MapDb::setTerrainSpan(float cellSize, uint32_t samples, uint64_t firstIndex, const std::vector<float>& heights) {
    constexpr uint32_t kMaxSamples = 16384;   // far above any Arma terrain
    const uint64_t total = static_cast<uint64_t>(samples) * samples;
    if (samples == 0 || samples > kMaxSamples || heights.empty() || firstIndex >= total || heights.size() > total - firstIndex) {
        RTG_LOGW("mapdb", "terrain chunk refused: %zu heights at %llu, %u samples", heights.size(),
                 static_cast<unsigned long long>(firstIndex), samples);
        return;
    }
    std::unique_lock lock(impl_->mu);
    Impl& s = *impl_;
    if (s.terrainPending.samples != samples || s.terrainPending.cellSize != cellSize) {
        s.terrainPending = {};
        s.terrainPending.world = s.world;
        s.terrainPending.cellSize = cellSize;
        s.terrainPending.samples = samples;
        s.terrainPending.heights.assign(static_cast<size_t>(total), 0.0f);
        s.terrainSeen.assign(static_cast<size_t>(total), 0);
        s.terrainSeenCount = 0;
    }
    std::copy(heights.begin(), heights.end(), s.terrainPending.heights.begin() + static_cast<ptrdiff_t>(firstIndex));
    for (uint64_t i = firstIndex; i < firstIndex + heights.size(); ++i) {
        if (!s.terrainSeen[static_cast<size_t>(i)]) { s.terrainSeen[static_cast<size_t>(i)] = 1; ++s.terrainSeenCount; }
    }
    if (s.terrainSeenCount == total) {
        s.terrain = std::make_shared<const TerrainInfo>(std::move(s.terrainPending));
        s.terrainPending = {};
        s.terrainSeen = {};
        s.terrainSeenCount = 0;
        RTG_LOGI("mapdb", "terrain complete: %u x %u samples, cell %.2f m", samples, samples, static_cast<double>(cellSize));
    }
}

std::shared_ptr<const TerrainInfo> MapDb::terrain() const {
    ReadLock lock(impl_->mu);
    return impl_->terrain;
}

bool MapDb::heightAt(double x, double y, float& outZ) const {
    const std::shared_ptr<const TerrainInfo> t = terrain();
    if (!t || t->cellSize <= 0 || t->samples < 2) return false;
    const double gx = x / t->cellSize, gy = y / t->cellSize;
    const double last = static_cast<double>(t->samples - 1);
    if (gx < 0 || gy < 0 || gx > last || gy > last) return false;
    const uint32_t x0 = std::min(static_cast<uint32_t>(gx), t->samples - 2);
    const uint32_t y0 = std::min(static_cast<uint32_t>(gy), t->samples - 2);
    const float fx = static_cast<float>(gx - x0), fy = static_cast<float>(gy - y0);
    const float* row0 = t->heights.data() + static_cast<size_t>(y0) * t->samples + x0;
    const float* row1 = row0 + t->samples;
    const float south = row0[0] + (row0[1] - row0[0]) * fx;
    const float north = row1[0] + (row1[1] - row1[0]) * fx;
    outZ = south + (north - south) * fy;
    return true;
}

bool MapDb::save() {
    {
        std::unique_lock lock(impl_->mu);
        impl_->scanDone = true;   // "mapEnd": SQF has sent every tile
        if (!impl_->completeLocked()) {
            RTG_LOGW("mapdb", "mapEnd before the terrain was complete: not cached this session");
            return false;
        }
    }
    requestMissingModels(SIZE_MAX);
    // 100 MB and more for a big map: written by a worker, never by Arma's script thread.
    if (impl_->saveQueued.exchange(true)) return true;
    Impl* impl = impl_.get();
    jobs::run([impl] {
        impl->saveQueued.store(false);
        try {
            impl->writeFile();
        } catch (const std::exception& e) {
            RTG_LOGE("mapdb", "save failed: %s", e.what());
        }
    }, nullptr, jobs::Priority::Background);
    return true;
}

bool MapDb::saveNow() {
    try {
        return impl_->writeFile();
    } catch (const std::exception& e) {
        RTG_LOGE("mapdb", "save failed: %s", e.what());
        return false;
    }
}

size_t MapDb::size() const {
    ReadLock lock(impl_->mu);
    return impl_->objects.size();
}

void MapDb::forEachInBox(double minX, double minY, double maxX, double maxY, const std::function<void(const MapObject&)>& fn) const {
    if (!(minX <= maxX) || !(minY <= maxY)) return;
    // fn runs under the reader lock: it may call the read functions, but nothing that edits the database.
    ReadLock lock(impl_->mu);
    const Impl& s = *impl_;
    MapObject scratch;
    const auto visit = [&](const std::vector<uint32_t>& ids) {
        for (uint32_t id : ids) {
            const Rec& r = s.objects[id];
            if (r.x < minX || r.x > maxX || r.y < minY || r.y > maxY) continue;
            s.fillLocked(id, scratch);
            fn(scratch);
        }
    };
    const int64_t cx0 = static_cast<int64_t>(std::floor(minX / kCellSize)), cx1 = static_cast<int64_t>(std::floor(maxX / kCellSize));
    const int64_t cy0 = static_cast<int64_t>(std::floor(minY / kCellSize)), cy1 = static_cast<int64_t>(std::floor(maxY / kCellSize));
    const double cellsInBox = static_cast<double>(cx1 - cx0 + 1) * static_cast<double>(cy1 - cy0 + 1);
    if (cellsInBox >= static_cast<double>(s.grid.size())) {
        // A box bigger than the map: walking the cells that exist is cheaper than probing empty ones.
        for (const auto& cell : s.grid) visit(cell.second);
        return;
    }
    for (int64_t cy = cy0; cy <= cy1; ++cy) {
        for (int64_t cx = cx0; cx <= cx1; ++cx) {
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cy);
            const auto it = s.grid.find(key);
            if (it != s.grid.end()) visit(it->second);
        }
    }
}

uint64_t MapDb::changeCounter() const {
    return impl_->counter.load(std::memory_order_acquire);   // lock-free: the renderer polls this every frame
}

void MapDb::changesSince(uint64_t counter, std::vector<uint32_t>& ids) const {
    ids.clear();
    ReadLock lock(impl_->mu);
    const Impl& s = *impl_;
    const uint64_t now = s.changeBase + s.changeLog.size();
    if (counter >= now) return;
    for (uint64_t c = counter; c < s.changeBase; ++c) ids.push_back(static_cast<uint32_t>(c));
    const size_t firstNew = ids.size();
    const size_t logStart = counter > s.changeBase ? static_cast<size_t>(counter - s.changeBase) : 0;
    ids.insert(ids.end(), s.changeLog.begin() + static_cast<ptrdiff_t>(logStart), s.changeLog.end());
    // An object edited twice is reported once.
    std::sort(ids.begin() + static_cast<ptrdiff_t>(firstNew), ids.end());
    ids.erase(std::unique(ids.begin() + static_cast<ptrdiff_t>(firstNew), ids.end()), ids.end());
    if (firstNew > 0 && ids.size() > firstNew) {
        // Drop logged ids that the implicit range already covers.
        const uint32_t base = static_cast<uint32_t>(s.changeBase);
        const uint32_t from = static_cast<uint32_t>(counter);
        ids.erase(std::remove_if(ids.begin() + static_cast<ptrdiff_t>(firstNew), ids.end(),
                                 [=](uint32_t id) { return id >= from && id < base; }), ids.end());
    }
}

const MapObject& MapDb::object(uint32_t id) const {
    thread_local MapObject scratch;
    ReadLock lock(impl_->mu);
    if (id < impl_->objects.size()) {
        impl_->fillLocked(id, scratch);
    } else {
        scratch = MapObject{};
        scratch.id = id;
        scratch.flags = MapHidden;   // unknown id: nothing to draw
    }
    return scratch;
}

uint32_t MapDb::modelCount() const {
    ReadLock lock(impl_->mu);
    return static_cast<uint32_t>(impl_->models.size());
}

std::string MapDb::modelPath(uint32_t modelIndex) const {
    ReadLock lock(impl_->mu);
    return modelIndex < impl_->models.size() ? impl_->models[modelIndex].path : std::string();
}

uint32_t MapDb::modelIndexOf(uint32_t objectId) const {
    ReadLock lock(impl_->mu);
    return objectId < impl_->objects.size() ? impl_->objects[objectId].model : kNoModel;
}

uint32_t MapDb::modelUseCount(uint32_t modelIndex) const {
    ReadLock lock(impl_->mu);
    return modelIndex < impl_->models.size() ? impl_->models[modelIndex].uses : 0;
}

void MapDb::setModelMesh(const std::string& modelPath, MeshKey mesh) {
    const std::string path = normaliseModelPath(modelPath);
    std::unique_lock lock(impl_->mu);
    Impl& s = *impl_;
    const auto it = s.modelIndex.find(path);
    if (it == s.modelIndex.end() || s.models[it->second].mesh == mesh) return;
    s.models[it->second].mesh = mesh;
    // Every object of the model now has something to draw: report each as changed.
    for (uint32_t id = 0; id < s.objects.size(); ++id) {
        if (s.objects[id].model == it->second) s.changeLog.push_back(id);
    }
    s.counter.store(s.changeBase + s.changeLog.size(), std::memory_order_release);
}

void MapDb::requestMissingModels(size_t maxModels) {
    std::vector<std::pair<uint32_t, std::string>> missing;
    {
        ReadLock lock(impl_->mu);
        for (const Model& m : impl_->models) {
            if (m.mesh == 0 && m.uses > 0) missing.emplace_back(m.uses, m.path);
        }
    }
    // Most used first: the few hundred most common models cover most of what is on screen.
    std::sort(missing.begin(), missing.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    size_t asked = 0;
    for (const auto& m : missing) {
        if (asked >= maxModels) break;
        if (assetCache().hasModel(m.second) || isEncryptedModelPath(m.second)) continue;
        assetCache().requestModel(m.second);
        ++asked;
    }
    if (asked > 0) RTG_LOGI("mapdb", "%zu models queued for the capture trial (%zu not yet captured)", asked, missing.size());
}

MapDb::Stats MapDb::stats() const {
    ReadLock lock(impl_->mu);
    const Impl& s = *impl_;
    Stats out;
    out.objects = s.objects.size();
    out.models = s.models.size();
    out.cells = s.grid.size();
    for (const Rec& r : s.objects) {
        if (r.flags & MapHidden) ++out.hidden;
        if (r.flags & MapDestroyed) ++out.destroyed;
        if (r.flags & MapAdded) ++out.added;
    }
    out.encryptedDropped = s.encryptedDropped;
    out.fromCache = s.fromCache;
    out.complete = s.completeLocked();
    out.terrain = s.terrain != nullptr;
    return out;
}

}  // namespace rtg
