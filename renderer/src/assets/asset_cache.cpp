// Package 5: the per-PC cache of meshes, textures and materials captured from Arma's own draws.
// One file per mesh and per texture, named by content key, plus index.bin (models, materials, keys).
// Everything is written by a worker; readers on the render thread and workers share a reader lock.
#include "assets/asset_cache.h"
#include "capture/frame_data.h"
#include "world/cache_file.h"
#include "world/map_db.h"
#include "core/jobs.h"
#include "core/log.h"
#include <atomic>
#include <cwchar>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>

namespace rtg {
namespace {

constexpr uint32_t kIndexMagic = 0x49475452;   // "RTGI"
constexpr uint32_t kMeshMagic = 0x48475452;    // "RTGH"
constexpr uint32_t kTextureMagic = 0x54475452; // "RTGT"
constexpr uint32_t kFormatVersion = 1;

struct ModelEntry {
    ModelRecord record;
    std::vector<MeshKey> keys;
};

std::wstring keyFile(const std::wstring& folder, wchar_t kind, uint64_t key) {
    wchar_t name[40];
    swprintf(name, 40, L"\\%lc_%016llx.bin", kind, static_cast<unsigned long long>(key));
    return folder + name;
}

void writeMesh(cachefile::Writer& w, const MeshData& m) {
    w.u64(m.key);
    w.u32(m.vertexStride);
    w.podVector(m.vertices);
    w.podVector(m.indices);
    w.u64(m.lods.size());
    for (const MeshLod& l : m.lods) { w.u32(l.firstIndex); w.u32(l.indexCount); w.f32(l.error); }
    w.podVector(m.clusterOffsets);
    for (float c : m.boundsCenter) w.f32(c);
    w.f32(m.boundsRadius);
    w.u32(m.inputLayoutId);
    w.u64(m.material);
}

bool readMesh(cachefile::Reader& r, MeshData& m) {
    m.key = r.u64();
    m.vertexStride = r.u32();
    r.podVector(m.vertices);
    r.podVector(m.indices);
    const uint64_t lodCount = r.u64();
    if (!r.ok() || lodCount > r.remaining() / 12) return false;
    m.lods.resize(static_cast<size_t>(lodCount));
    for (MeshLod& l : m.lods) { l.firstIndex = r.u32(); l.indexCount = r.u32(); l.error = r.f32(); }
    r.podVector(m.clusterOffsets);
    for (float& c : m.boundsCenter) c = r.f32();
    m.boundsRadius = r.f32();
    m.inputLayoutId = r.u32();
    m.material = r.u64();
    if (!r.ok()) return false;
    // A file that passes its checksum can still be from a buggy build: never hand out ranges past the data.
    for (const MeshLod& l : m.lods) {
        if (static_cast<uint64_t>(l.firstIndex) + l.indexCount > m.indices.size()) return false;
    }
    return true;
}

}  // namespace

MaterialKey materialKeyOf(const MaterialRecord& m) {
    Hash64 h = hash64(&m.vs, sizeof(m.vs));
    h = hash64(&m.ps, sizeof(m.ps), h);
    h = hash64(&m.inputLayoutId, sizeof(m.inputLayoutId), h);
    return hash64(m.textures, sizeof(m.textures), h);
}

MeshKey meshKeyFor(Hash64 vbContentKey, Hash64 ibContentKey, uint32_t vbOffset, uint32_t vertexStride,
                   uint32_t startIndex, uint32_t indexCount, int32_t baseVertex) {
    const uint64_t parts[7] = {vbContentKey, ibContentKey, vbOffset, vertexStride, startIndex, indexCount,
                               static_cast<uint64_t>(static_cast<int64_t>(baseVertex))};
    return hash64(parts, sizeof(parts));
}

MeshKey meshKeyForDraw(const DrawRecord& d) {
    if (d.vb[0].contentKey == 0 || (d.ib.resourceId != 0 && d.ib.contentKey == 0)) return 0;
    // Non-indexed draws use the vertex range in place of the index range.
    const bool indexed = d.ib.resourceId != 0;
    return meshKeyFor(d.vb[0].contentKey, d.ib.contentKey, d.vb[0].offset, d.vb[0].stride,
                      indexed ? d.startIndex : d.startVertex, indexed ? d.indexCount : d.vertexCount,
                      indexed ? static_cast<int32_t>(d.baseVertex) : 0);
}

struct AssetCache::Impl {
    mutable std::shared_mutex mu;
    std::wstring folder;
    std::unordered_map<MeshKey, std::unique_ptr<MeshData>> meshes;
    std::unordered_map<TextureKey, std::unique_ptr<TextureData>> textures;
    std::unordered_map<MaterialKey, std::unique_ptr<MaterialRecord>> materials;
    std::unordered_set<uint64_t> meshOnDisk, textureOnDisk, meshDirty, textureDirty;
    std::unordered_map<std::string, std::unique_ptr<ModelEntry>> models;
    // A model bound a second time keeps its first entry alive here, because meshesForModel() and
    // model() hand out plain pointers.
    std::vector<std::unique_ptr<ModelEntry>> retired;
    std::vector<std::unique_ptr<MeshData>> retiredMeshes;        // purged as encrypted while possibly in use
    std::vector<std::unique_ptr<TextureData>> retiredTextures;
    std::deque<std::string> pending;
    std::unordered_set<std::string> pendingSet, failed;
    size_t refusedEncrypted = 0;
    uint64_t bytesOnDisk = 0;
    bool indexDirty = false;
    std::atomic<bool> flushQueued{false};
    std::mutex flushMu;   // one flush at a time

    void dropPendingLocked(const std::string& path) {
        if (pendingSet.erase(path) == 0) return;
        for (auto it = pending.begin(); it != pending.end(); ++it) {
            if (*it == path) { pending.erase(it); break; }
        }
    }

    void bindLocked(std::unique_ptr<ModelEntry> entry) {
        const std::string path = entry->record.path;
        auto it = models.find(path);
        if (it != models.end()) {
            retired.push_back(std::move(it->second));
            it->second = std::move(entry);
        } else {
            models.emplace(path, std::move(entry));
        }
        dropPendingLocked(path);
        failed.erase(path);
        indexDirty = true;
    }

    // Models whose path is on the encrypted-content blocklist (a prefix added after they were cached)
    // are removed, together with the mesh and texture files only they use. Returns how many models went;
    // files to delete are appended to doomed (deleted by the caller, outside the lock).
    // Textures have no path of their own: a texture is judged by the models that use it.
    size_t purgeEncryptedLocked(std::vector<std::wstring>& doomed) {
        std::unordered_set<uint64_t> blockedMeshes, blockedMaterials, keptMeshes, keptMaterials;
        size_t dropped = 0;
        for (auto it = models.begin(); it != models.end();) {
            const bool blocked = isEncryptedModelPath(it->first);
            for (const ModelPiece& p : it->second->record.pieces) {
                (blocked ? blockedMeshes : keptMeshes).insert(p.mesh);
                (blocked ? blockedMaterials : keptMaterials).insert(p.material);
            }
            if (blocked) {
                retired.push_back(std::move(it->second));   // pointers to it may be out; nothing looks it up again
                it = models.erase(it);
                ++dropped;
            } else {
                ++it;
            }
        }
        if (dropped == 0) return 0;
        std::unordered_set<uint64_t> blockedTextures, keptTextures;
        for (const auto& kv : materials) {
            const bool kept = keptMaterials.count(kv.first) != 0;
            if (!kept && !blockedMaterials.count(kv.first)) continue;
            for (TextureKey t : kv.second->textures) {
                if (t != 0) (kept ? keptTextures : blockedTextures).insert(t);
            }
        }
        for (uint64_t key : blockedMeshes) {
            if (key == 0 || keptMeshes.count(key)) continue;
            if (meshOnDisk.erase(key)) doomed.push_back(keyFile(folder, L'm', key));
            meshDirty.erase(key);
            const auto loaded = meshes.find(key);
            if (loaded != meshes.end()) {
                // A worker may be reading it this instant: taken out of use, freed with the cache.
                retiredMeshes.push_back(std::move(loaded->second));
                meshes.erase(loaded);
            }
        }
        for (uint64_t key : blockedTextures) {
            if (keptTextures.count(key)) continue;
            if (textureOnDisk.erase(key)) doomed.push_back(keyFile(folder, L't', key));
            textureDirty.erase(key);
            const auto loaded = textures.find(key);
            if (loaded != textures.end()) {
                retiredTextures.push_back(std::move(loaded->second));
                textures.erase(loaded);
            }
        }
        for (uint64_t key : blockedMaterials) {
            if (!keptMaterials.count(key)) materials.erase(key);
        }
        indexDirty = true;
        return dropped;
    }

    bool loadIndex() {
        std::vector<uint8_t> payload;
        if (!cachefile::read(folder + L"\\index.bin", kIndexMagic, kFormatVersion, payload)) return false;
        cachefile::Reader r(payload.data(), payload.size());
        const uint32_t modelCount = r.u32();
        for (uint32_t i = 0; i < modelCount && r.ok(); ++i) {
            auto entry = std::make_unique<ModelEntry>();
            entry->record.path = r.str();
            entry->record.steps = r.u32();
            entry->record.armaLodsSeen = r.u32() != 0;
            const uint32_t pieces = r.u32();
            if (!r.ok() || pieces > r.remaining() / 28) return false;
            for (uint32_t p = 0; p < pieces; ++p) {
                ModelPiece piece;
                piece.mesh = r.u64(); piece.material = r.u64();
                piece.stepMask = r.u32(); piece.triangles = r.u32(); piece.passKind = r.u32();
                entry->record.pieces.push_back(piece);
                entry->keys.push_back(piece.mesh);
            }
            std::string path = entry->record.path;
            models[std::move(path)] = std::move(entry);
        }
        const uint32_t materialCount = r.u32();
        for (uint32_t i = 0; i < materialCount && r.ok(); ++i) {
            auto m = std::make_unique<MaterialRecord>();
            m->key = r.u64(); m->vs = r.u64(); m->ps = r.u64(); m->inputLayoutId = r.u32();
            for (TextureKey& t : m->textures) t = r.u64();
            const MaterialKey key = m->key;
            materials[key] = std::move(m);
        }
        std::vector<uint64_t> keys;
        r.podVector(keys);
        meshOnDisk.insert(keys.begin(), keys.end());
        r.podVector(keys);
        textureOnDisk.insert(keys.begin(), keys.end());
        const uint32_t failedCount = r.u32();
        for (uint32_t i = 0; i < failedCount && r.ok(); ++i) failed.insert(r.str());
        bytesOnDisk = r.u64();
        return r.ok();
    }

    std::vector<uint8_t> serialiseIndexLocked() const {
        cachefile::Writer w;
        w.u32(static_cast<uint32_t>(models.size()));
        for (const auto& kv : models) {
            const ModelRecord& rec = kv.second->record;
            w.str(rec.path);
            w.u32(rec.steps);
            w.u32(rec.armaLodsSeen ? 1u : 0u);
            w.u32(static_cast<uint32_t>(rec.pieces.size()));
            for (const ModelPiece& p : rec.pieces) { w.u64(p.mesh); w.u64(p.material); w.u32(p.stepMask); w.u32(p.triangles); w.u32(p.passKind); }
        }
        w.u32(static_cast<uint32_t>(materials.size()));
        for (const auto& kv : materials) {
            const MaterialRecord& m = *kv.second;
            w.u64(m.key); w.u64(m.vs); w.u64(m.ps); w.u32(m.inputLayoutId);
            for (TextureKey t : m.textures) w.u64(t);
        }
        // Only keys whose files are written go in the index, so the index never names a missing file.
        w.podVector(std::vector<uint64_t>(meshOnDisk.begin(), meshOnDisk.end()));
        w.podVector(std::vector<uint64_t>(textureOnDisk.begin(), textureOnDisk.end()));
        w.u32(static_cast<uint32_t>(failed.size()));
        for (const std::string& f : failed) w.str(f);
        w.u64(bytesOnDisk);
        return std::move(w.bytes);
    }

    void flushAll() {
        std::lock_guard<std::mutex> one(flushMu);
        std::vector<uint64_t> meshKeys, textureKeys;
        std::wstring dir;
        {
            std::shared_lock lock(mu);
            if (folder.empty()) return;
            dir = folder;
            meshKeys.assign(meshDirty.begin(), meshDirty.end());
            textureKeys.assign(textureDirty.begin(), textureDirty.end());
            if (meshKeys.empty() && textureKeys.empty() && !indexDirty) return;
        }
        uint64_t written = 0;
        std::vector<uint64_t> meshDone, textureDone;
        for (uint64_t key : meshKeys) {
            cachefile::Writer w;
            {
                // Entries are never changed after they are stored, and unload skips dirty ones,
                // so the pointer stays good while we serialise.
                std::shared_lock lock(mu);
                const auto it = meshes.find(key);
                if (it == meshes.end()) continue;
                writeMesh(w, *it->second);
            }
            if (cachefile::writeAtomic(keyFile(dir, L'm', key), kMeshMagic, kFormatVersion, w.bytes)) {
                meshDone.push_back(key);
                written += w.bytes.size();
            }
        }
        for (uint64_t key : textureKeys) {
            cachefile::Writer w;
            {
                std::shared_lock lock(mu);
                const auto it = textures.find(key);
                if (it == textures.end()) continue;
                const TextureData& t = *it->second;
                w.u64(t.key); w.u32(t.width); w.u32(t.height); w.u32(t.mips); w.u32(t.format);
                w.podVector(t.pixels);
            }
            if (cachefile::writeAtomic(keyFile(dir, L't', key), kTextureMagic, kFormatVersion, w.bytes)) {
                textureDone.push_back(key);
                written += w.bytes.size();
            }
        }
        std::vector<uint8_t> index;
        {
            std::unique_lock lock(mu);
            for (uint64_t key : meshDone) { meshDirty.erase(key); meshOnDisk.insert(key); }
            for (uint64_t key : textureDone) { textureDirty.erase(key); textureOnDisk.insert(key); }
            bytesOnDisk += written;
            indexDirty = false;
            index = serialiseIndexLocked();
        }
        if (!cachefile::writeAtomic(dir + L"\\index.bin", kIndexMagic, kFormatVersion, index)) {
            std::unique_lock lock(mu);
            indexDirty = true;   // try again at the next flush
        }
        RTG_LOGI("assets", "flushed %zu meshes, %zu textures (%.1f MB) to %s", meshDone.size(), textureDone.size(),
                 static_cast<double>(written) / 1048576.0, cachefile::logName(dir).c_str());
    }
};

AssetCache::AssetCache() : impl_(std::make_unique<Impl>()) {}
AssetCache::~AssetCache() = default;

AssetCache& assetCache() {
    static AssetCache cache;
    return cache;
}

bool AssetCache::open(const std::wstring& folder) {
    std::wstring dir = folder;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (!cachefile::ensureFolder(dir)) {
        RTG_LOGW("assets", "cannot create %s: captured assets will not be kept", cachefile::logName(dir).c_str());
        return false;
    }
    // <profile>/rtg_renderer/cache/assets -> <profile>/rtg_renderer/ebo_blocklist.txt
    std::wstring base = dir;
    for (int up = 0; up < 2; ++up) {
        const size_t slash = base.find_last_of(L"\\/");
        if (slash == std::wstring::npos) break;
        base.resize(slash);
    }
    loadEncryptedBlocklist(base + L"\\ebo_blocklist.txt");

    std::vector<std::wstring> doomed;
    {
        std::unique_lock lock(impl_->mu);
        const bool sameFolder = impl_->folder == dir;   // a second mission in the same session
        bool hadIndex = true;
        if (!sameFolder) {
            impl_->folder = dir;
            hadIndex = impl_->loadIndex();
        }
        // The blocklist file is read again at every open, so the purge runs at every open too.
        const size_t dropped = impl_->purgeEncryptedLocked(doomed);
        if (!sameFolder || dropped > 0) {
            RTG_LOGI("assets", "%s: %s, %zu models, %zu meshes, %zu textures; %zu models dropped as encrypted, %zu files deleted",
                     cachefile::logName(dir).c_str(), hadIndex ? "index loaded" : "new cache", impl_->models.size(),
                     impl_->meshOnDisk.size(), impl_->textureOnDisk.size(), dropped, doomed.size());
        }
    }
    for (const std::wstring& file : doomed) cachefile::remove(file);
    if (!doomed.empty()) flush();   // the index must stop naming the deleted files
    return true;
}

std::wstring AssetCache::folder() const {
    std::shared_lock lock(impl_->mu);
    return impl_->folder;
}

void AssetCache::bindModel(const std::string& modelPath, const std::vector<MeshKey>& meshes) {
    ModelRecord rec;
    rec.path = modelPath;
    for (MeshKey k : meshes) {
        ModelPiece p;
        p.mesh = k;
        rec.pieces.push_back(p);
    }
    bindModelRecord(std::move(rec));
}

void AssetCache::bindModelRecord(ModelRecord&& r) {
    r.path = normaliseModelPath(r.path);
    if (isEncryptedModelPath(r.path)) {
        RTG_LOGW("assets", "%s is encrypted content: not bound", r.path.c_str());
        std::unique_lock lock(impl_->mu);
        ++impl_->refusedEncrypted;
        return;
    }
    auto entry = std::make_unique<ModelEntry>();
    for (const ModelPiece& p : r.pieces) entry->keys.push_back(p.mesh);
    const std::string path = r.path;
    const MeshKey first = entry->keys.empty() ? 0 : entry->keys.front();
    entry->record = std::move(r);
    {
        std::unique_lock lock(impl_->mu);
        impl_->bindLocked(std::move(entry));
    }
    // Outside our lock: the map database takes its own, and it calls into us under that lock.
    if (first != 0) mapDb().setModelMesh(path, first);
}

const std::vector<MeshKey>* AssetCache::meshesForModel(const std::string& modelPath) const {
    const std::string path = normaliseModelPath(modelPath);
    std::shared_lock lock(impl_->mu);
    const auto it = impl_->models.find(path);
    return it == impl_->models.end() ? nullptr : &it->second->keys;
}

const ModelRecord* AssetCache::model(const std::string& modelPath) const {
    const std::string path = normaliseModelPath(modelPath);
    std::shared_lock lock(impl_->mu);
    const auto it = impl_->models.find(path);
    return it == impl_->models.end() ? nullptr : &it->second->record;
}

bool AssetCache::hasModel(const std::string& modelPath) const {
    const std::string path = normaliseModelPath(modelPath);
    std::shared_lock lock(impl_->mu);
    return impl_->models.find(path) != impl_->models.end();
}

void AssetCache::requestModel(const std::string& modelPath) {
    const std::string path = normaliseModelPath(modelPath);
    if (path.empty()) return;
    const bool encrypted = isEncryptedModelPath(path);
    std::unique_lock lock(impl_->mu);
    if (encrypted) { ++impl_->refusedEncrypted; return; }
    if (impl_->models.count(path) || impl_->failed.count(path)) return;
    if (impl_->pendingSet.insert(path).second) impl_->pending.push_back(path);
}

std::vector<std::string> AssetCache::pendingModels(size_t max) {
    std::shared_lock lock(impl_->mu);
    std::vector<std::string> out;
    for (const std::string& p : impl_->pending) {
        if (out.size() >= max) break;
        out.push_back(p);
    }
    return out;
}

void AssetCache::markModelFailed(const std::string& modelPath) {
    const std::string path = normaliseModelPath(modelPath);
    std::unique_lock lock(impl_->mu);
    impl_->dropPendingLocked(path);
    if (impl_->failed.insert(path).second) impl_->indexDirty = true;
}

void AssetCache::storeMesh(MeshData&& m) {
    if (m.key == 0) return;
    std::unique_lock lock(impl_->mu);
    // Content-addressed: the same key is the same data, so the first copy stays (pointers to it are out).
    if (impl_->meshes.count(m.key) || impl_->meshOnDisk.count(m.key)) return;
    const MeshKey key = m.key;
    impl_->meshes.emplace(key, std::make_unique<MeshData>(std::move(m)));
    impl_->meshDirty.insert(key);
}

void AssetCache::storeTexture(TextureData&& t) {
    if (t.key == 0) return;
    std::unique_lock lock(impl_->mu);
    if (impl_->textures.count(t.key) || impl_->textureOnDisk.count(t.key)) return;
    const TextureKey key = t.key;
    impl_->textures.emplace(key, std::make_unique<TextureData>(std::move(t)));
    impl_->textureDirty.insert(key);
}

void AssetCache::storeMaterial(const MaterialRecord& m) {
    if (m.key == 0) return;
    std::unique_lock lock(impl_->mu);
    if (impl_->materials.count(m.key)) return;
    impl_->materials.emplace(m.key, std::make_unique<MaterialRecord>(m));
    impl_->indexDirty = true;
}

const MaterialRecord* AssetCache::material(MaterialKey k) const {
    std::shared_lock lock(impl_->mu);
    const auto it = impl_->materials.find(k);
    return it == impl_->materials.end() ? nullptr : it->second.get();
}

const MeshData* AssetCache::mesh(MeshKey k) const {
    std::wstring dir;
    {
        std::shared_lock lock(impl_->mu);
        const auto it = impl_->meshes.find(k);
        if (it != impl_->meshes.end()) return it->second.get();
        if (!impl_->meshOnDisk.count(k)) return nullptr;
        dir = impl_->folder;
    }
    std::vector<uint8_t> payload;
    auto loaded = std::make_unique<MeshData>();
    bool ok = cachefile::read(keyFile(dir, L'm', k), kMeshMagic, kFormatVersion, payload);
    if (ok) {
        cachefile::Reader r(payload.data(), payload.size());
        ok = readMesh(r, *loaded) && loaded->key == k;
    }
    std::unique_lock lock(impl_->mu);
    if (!ok) {
        // Deleted or damaged: forget it so the model can be captured again.
        if (impl_->meshOnDisk.erase(k)) {
            impl_->indexDirty = true;
            RTG_LOGW("assets", "mesh %016llx is unreadable on disk and was dropped", static_cast<unsigned long long>(k));
        }
        return nullptr;
    }
    const auto inserted = impl_->meshes.emplace(k, std::move(loaded));   // another thread may have won; then theirs is returned
    return inserted.first->second.get();
}

const TextureData* AssetCache::texture(TextureKey k) const {
    std::wstring dir;
    {
        std::shared_lock lock(impl_->mu);
        const auto it = impl_->textures.find(k);
        if (it != impl_->textures.end()) return it->second.get();
        if (!impl_->textureOnDisk.count(k)) return nullptr;
        dir = impl_->folder;
    }
    std::vector<uint8_t> payload;
    auto loaded = std::make_unique<TextureData>();
    bool ok = cachefile::read(keyFile(dir, L't', k), kTextureMagic, kFormatVersion, payload);
    if (ok) {
        cachefile::Reader r(payload.data(), payload.size());
        loaded->key = r.u64(); loaded->width = r.u32(); loaded->height = r.u32(); loaded->mips = r.u32(); loaded->format = r.u32();
        ok = r.podVector(loaded->pixels) && r.ok() && loaded->key == k;
    }
    std::unique_lock lock(impl_->mu);
    if (!ok) {
        if (impl_->textureOnDisk.erase(k)) {
            impl_->indexDirty = true;
            RTG_LOGW("assets", "texture %016llx is unreadable on disk and was dropped", static_cast<unsigned long long>(k));
        }
        return nullptr;
    }
    const auto inserted = impl_->textures.emplace(k, std::move(loaded));
    return inserted.first->second.get();
}

bool AssetCache::meshLoaded(MeshKey k) const {
    std::shared_lock lock(impl_->mu);
    return impl_->meshes.count(k) != 0;
}

bool AssetCache::textureLoaded(TextureKey k) const {
    std::shared_lock lock(impl_->mu);
    return impl_->textures.count(k) != 0;
}

bool AssetCache::hasMesh(MeshKey k) const {
    std::shared_lock lock(impl_->mu);
    return impl_->meshes.count(k) != 0 || impl_->meshOnDisk.count(k) != 0;
}

bool AssetCache::hasTexture(TextureKey k) const {
    std::shared_lock lock(impl_->mu);
    return impl_->textures.count(k) != 0 || impl_->textureOnDisk.count(k) != 0;
}

void AssetCache::unloadMesh(MeshKey k) {
    std::unique_lock lock(impl_->mu);
    if (impl_->meshOnDisk.count(k) && !impl_->meshDirty.count(k)) impl_->meshes.erase(k);
}

void AssetCache::unloadTexture(TextureKey k) {
    std::unique_lock lock(impl_->mu);
    if (impl_->textureOnDisk.count(k) && !impl_->textureDirty.count(k)) impl_->textures.erase(k);
}

void AssetCache::flush() {
    if (impl_->flushQueued.exchange(true)) return;
    Impl* impl = impl_.get();
    jobs::run([impl] {
        impl->flushQueued.store(false);
        try {
            impl->flushAll();
        } catch (const std::exception& e) {
            RTG_LOGE("assets", "flush failed: %s", e.what());
        }
    }, nullptr, jobs::Priority::Background);
}

void AssetCache::flushNow() {
    try {
        impl_->flushAll();
    } catch (const std::exception& e) {
        RTG_LOGE("assets", "flush failed: %s", e.what());
    }
}

AssetCache::Stats AssetCache::stats() const {
    std::shared_lock lock(impl_->mu);
    Stats s;
    s.models = impl_->models.size();
    s.meshes = impl_->meshOnDisk.size() + impl_->meshDirty.size();
    s.textures = impl_->textureOnDisk.size() + impl_->textureDirty.size();
    s.materials = impl_->materials.size();
    s.pending = impl_->pending.size();
    s.failed = impl_->failed.size();
    s.refusedEncrypted = impl_->refusedEncrypted;
    s.bytesOnDisk = impl_->bytesOnDisk;
    return s;
}

}  // namespace rtg
