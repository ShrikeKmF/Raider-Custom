#include "hook/registry.h"
#include "hook/hooks.h"
#include "capture/cb_pool.h"
#include "capture/draw_meta.h"
#include "probe/shader_registry.h"
#include "probe/shader_table.h"
#include "core/jobs.h"
#include "core/log.h"
#include <d3d11.h>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <unordered_map>

namespace rtg::hook {

namespace detail {
void resourceDestroyed(void* resource);   // hooks.cpp: tells listeners
void substitutedMapLost();                // hooks.cpp: one map fewer where Arma holds our memory
}

namespace {
// Under the record's lock. The shadow goes; if Arma is still writing into it, it is set aside instead.
void dropShadowLocked(ResourceRecord& r) {
    if (r.mapped) {
        r.mapped = false;
        r.retired = std::move(r.shadow);
        detail::substitutedMapLost();
    } else {
        r.shadow.reset();
    }
}

// {6B0B7F2E-5C55-4B5C-9E0D-3A1E7B52A9C4}: private-data slot holding our destroy notifier.
const GUID kNotifierGuid = {0x6b0b7f2e, 0x5c55, 0x4b5c, {0x9e, 0x0d, 0x3a, 0x1e, 0x7b, 0x52, 0xa9, 0xc4}};

// Lifetime tracking without hooking Release (which every COM call in the process would pay for):
// D3D11 releases an object's private data when the object is really destroyed, so a small COM object
// stored as private data gets its last Release exactly then. It does not depend on the hooks being in.
enum class Tracked : uint8_t { Resource, Shader, View, Query, Layout, State };

class DestroyNotifier final : public IUnknown {
public:
    DestroyNotifier(void* object, Tracked kind) : object_(object), kind_(kind) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == __uuidof(IUnknown)) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return refs_.fetch_add(1, std::memory_order_relaxed) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (left == 0) {
            void* object = object_;
            const Tracked kind = kind_;
            delete this;
            died(object, kind);
        }
        return left;
    }

private:
    virtual ~DestroyNotifier() = default;
    static void died(void* object, Tracked kind) {
        Registry& reg = registry();
        switch (kind) {
            case Tracked::Resource:
                if (ResourceRecord* rec = reg.resources.find(object)) {
                    rec->alive.store(false, std::memory_order_release);
                    rec->lock.lock();
                    dropShadowLocked(*rec);
                    rec->snapshot.reset();
                    rec->version = rec->snapshotVersion = 0;
                    rec->lock.unlock();
                }
                detail::resourceDestroyed(object);
                break;
            case Tracked::Shader:
                if (ShaderRecord* rec = reg.shaders.find(object)) rec->alive.store(false, std::memory_order_release);
                break;
            case Tracked::View:
                if (ViewRecord* rec = reg.views.find(object)) rec->alive.store(false, std::memory_order_release);
                break;
            case Tracked::Query:
                if (QueryRecord* rec = reg.queries.find(object)) rec->alive.store(false, std::memory_order_release);
                break;
            case Tracked::Layout:
                if (IdRecord* rec = reg.layouts.find(object)) rec->id.store(0, std::memory_order_release);
                break;
            case Tracked::State:
                if (IdRecord* rec = reg.states.find(object)) rec->id.store(0, std::memory_order_release);
                break;
        }
    }
    void* object_;
    Tracked kind_;
    std::atomic<ULONG> refs_{1};
};

// Call before marking the record alive: if the object already carried a notifier (D3D11 hands out the
// same state object for the same description), replacing it reports a death first.
void attachNotifier(void* object, Tracked kind) {
    DestroyNotifier* n = new (std::nothrow) DestroyNotifier(object, kind);
    if (!n) return;
    static_cast<ID3D11DeviceChild*>(object)->SetPrivateDataInterface(kNotifierGuid, n);
    n->Release();   // the object now holds the only reference
}

// Resets a record for a new object at this address.
void resetRecord(ResourceRecord& r, void* resource, uint8_t kind) {
    r.lock.lock();
    r.resource = resource;
    r.kind = kind;
    r.constantBuffer = false;
    r.backBuffer = false;
    r.contentKey.store(0, std::memory_order_relaxed);
    r.width = r.height = r.depth = r.mips = r.format = 0;
    r.samples = 1;
    r.bindFlags = r.usage = r.cpuAccess = 0;
    r.depthSince.store(0, std::memory_order_relaxed);
    r.depthWithColor.store(false, std::memory_order_relaxed);
    dropShadowLocked(r);
    r.snapshot.reset();
    r.version = r.snapshotVersion = 0;
    r.lock.unlock();
    r.missed.store(false, std::memory_order_relaxed);
    r.instanceStream.store(false, std::memory_order_relaxed);
}

std::atomic<uint64_t> g_madeAtBind{0};
std::atomic<uint32_t> g_contentEpoch{1};
inline uint32_t contentEpoch() { return g_contentEpoch.load(std::memory_order_relaxed); }

// What the table says about a shader, copied to where the draw path reads it without a lookup.
void applyTable(ShaderRecord& rec, const ShaderInfo* info) {
    rec.role.store(info ? static_cast<uint8_t>(info->role) : uint8_t{0}, std::memory_order_relaxed);
    rec.cameraFields.store(info && (info->field("viewProj") || (info->field("view") && info->field("proj"))), std::memory_order_relaxed);
    uint64_t named = 0;
    if (info)
        for (const auto& field : info->cb)
            if (field.second.stage >= 0 && field.second.stage < 3 && field.second.slot < kCbSlots)
                named |= 1ull << (16 * field.second.stage + field.second.slot);
    rec.tableCb.store(named, std::memory_order_relaxed);
    uint32_t instanceSlot = 0;
    if (info && info->stage == 0)
        for (const auto& input : info->inputs)
            if (input.first == "instanceWorld" && input.second.slot >= 1 && input.second.slot < 4) instanceSlot = input.second.slot;   // the name render/ reads
    rec.instanceSlot.store(static_cast<uint8_t>(instanceSlot), std::memory_order_relaxed);
    rec.shared.store(info && info->shared, std::memory_order_relaxed);
}

struct LayoutStore {
    std::mutex lock;
    std::unordered_map<Hash64, uint32_t> idByHash;
    std::vector<std::vector<InputElement>> layouts;   // index = id - 1
};
LayoutStore& layoutStore() {
    static LayoutStore s;
    return s;
}

struct StateStore {
    std::mutex lock;
    std::unordered_map<Hash64, uint32_t> idByHash;
    std::vector<std::vector<uint8_t>> descs;   // index = id - 1
};
StateStore& stateStore() {
    static StateStore s;
    return s;
}
}  // namespace

Registry& registry() {
    static Registry* r = new Registry();   // never destroyed: hooks may run during process exit
    return *r;
}

void contentsUnseenUntilNow() { g_contentEpoch.fetch_add(1, std::memory_order_relaxed); }

void ResourceRecord::writeShadow(const void* data, uint32_t size) {
    lock.lock();
    if (shadow && !mapped) {
        memcpy(shadow.get(), data, size < width ? size : width);
        ++version;
        seenEpoch = contentEpoch();
    }
    lock.unlock();
    missed.store(false, std::memory_order_relaxed);
}

void ResourceRecord::keepAsInstanceStream() {
    if (kind != 0 || constantBuffer || !width || width > kMaxInstanceStreamBytes || usage == D3D11_USAGE_IMMUTABLE) return;
    uint8_t* memory = static_cast<uint8_t*>(_aligned_malloc((static_cast<size_t>(width) + 63) & ~static_cast<size_t>(63), 64));
    if (!memory) return;
    lock.lock();
    if (!shadow) {
        shadow.reset(memory);
        memory = nullptr;
        version = snapshotVersion = 0;   // contents not seen yet
    }
    lock.unlock();
    _aligned_free(memory);
    missed.store(true, std::memory_order_relaxed);
    instanceStream.store(true, std::memory_order_release);
}

std::shared_ptr<const std::vector<uint8_t>> ResourceRecord::copyRange(uint64_t offset, uint64_t size) {
    if (!size || size > kMaxInstanceStreamBytes || missed.load(std::memory_order_relaxed)) return nullptr;
    auto out = capture::acquireCbVector(static_cast<size_t>(size));
    lock.lock();
    const bool known = shadow && !mapped && version != 0 && seenEpoch == contentEpoch() && offset + size <= width;
    if (known) memcpy(out->data(), shadow.get() + offset, static_cast<size_t>(size));
    lock.unlock();
    if (!known) return nullptr;
    return out;
}

void ResourceRecord::AlignedFree::operator()(uint8_t* p) const noexcept { _aligned_free(p); }

uint8_t* ResourceRecord::beginWrite(bool readersElsewhere) {
    if (readersElsewhere && constantBuffer) latest();   // the contents from before the map stay readable while Arma overwrites the shadow
    lock.lock();   // waits out a snapshot copy in progress, so no reader ever sees a half-written buffer
    uint8_t* memory = shadow.get();
    mapped = memory != nullptr;
    lock.unlock();
    return memory;
}

bool ResourceRecord::endWrite() {
    lock.lock();
    const bool was = mapped;
    if (was) {
        mapped = false;
        ++version;
        seenEpoch = contentEpoch();
    }
    lock.unlock();
    if (was) missed.store(false, std::memory_order_relaxed);
    return was;
}

void ResourceRecord::adopt(const std::shared_ptr<const std::vector<uint8_t>>& contents) {
    lock.lock();
    if (shadow && contents) {
        size_t n = contents->size() < width ? contents->size() : width;
        if (!mapped) memcpy(shadow.get(), contents->data(), n);   // mapped: Arma is writing there; its Unmap decides the contents
        snapshot = contents;
        snapshotVersion = ++version;
        seenEpoch = contentEpoch();
    }
    lock.unlock();
    // No contents: the list wrote the buffer where the hooks could not keep the bytes.
    missed.store(!contents, std::memory_order_relaxed);
}

std::shared_ptr<const std::vector<uint8_t>> ResourceRecord::latest() {
    std::shared_ptr<const std::vector<uint8_t>> result;
    if (missed.load(std::memory_order_relaxed)) return result;
    lock.lock();
    if (seenEpoch != contentEpoch()) {
        lock.unlock();
        return result;
    }
    bool stale = shadow && !mapped && version != 0 && (!snapshot || snapshotVersion != version);
    // Mapped: the shadow is being overwritten. Only a snapshot of exactly the contents before the map is
    // right; an older one would be wrong contents, so then there is nothing to give.
    if (!stale && (!mapped || snapshotVersion == version)) result = snapshot;
    uint32_t size = width;
    lock.unlock();
    if (!stale) return result;

    // Allocate outside the lock, then copy under it; if another upload slipped in between, the copy is simply newer.
    auto fresh = capture::acquireCbVector(size);
    lock.lock();
    if (shadow && !mapped && width == size) {
        memcpy(fresh->data(), shadow.get(), size);
        snapshot = fresh;
        snapshotVersion = version;
        result = snapshot;
    }
    lock.unlock();
    return result;
}

uint32_t formatBytes(uint32_t f, bool* blockCompressed) {
    if (blockCompressed) *blockCompressed = false;
    auto block = [&](uint32_t bytes) {
        if (blockCompressed) *blockCompressed = true;
        return bytes;
    };
    if (f >= 1 && f <= 4) return 16;        // R32G32B32A32
    if (f >= 5 && f <= 8) return 12;        // R32G32B32
    if (f >= 9 && f <= 14) return 8;        // R16G16B16A16
    if (f >= 15 && f <= 22) return 8;       // R32G32, R32G8X24
    if (f >= 23 && f <= 47) return 4;       // R10G10B10A2, R11G11B10, R8G8B8A8, R16G16, R32, R24G8
    if (f >= 48 && f <= 59) return 2;       // R8G8, R16
    if (f >= 60 && f <= 65) return 1;       // R8, A8
    if (f == 67 || f == 68 || f == 69) return 4;   // R9G9B9E5, R8G8_B8G8, G8R8_G8B8
    if (f >= 70 && f <= 72) return block(8);    // BC1
    if (f >= 73 && f <= 78) return block(16);   // BC2, BC3
    if (f >= 79 && f <= 81) return block(8);    // BC4
    if (f >= 82 && f <= 84) return block(16);   // BC5
    if (f == 85 || f == 86) return 2;       // B5G6R5, B5G5R5A1
    if (f >= 87 && f <= 93) return 4;       // B8G8R8A8, B8G8R8X8
    if (f >= 94 && f <= 99) return block(16);   // BC6H, BC7
    if (f == 115) return 2;                 // B4G4R4A4
    return 0;
}

Hash64 hashTextureLevel(uint32_t format, const void* data, uint32_t rowPitch, uint32_t width, uint32_t height) {
    bool blocks = false;
    uint32_t unit = formatBytes(format, &blocks);
    if (!unit || !data || !width || !height) return 0;
    uint32_t rowBytes = blocks ? ((width + 3) / 4) * unit : width * unit;
    uint32_t rows = blocks ? (height + 3) / 4 : height;
    if (rowPitch < rowBytes) return 0;   // a pitch that cannot hold a row: do not guess how far the data goes
    Hash64 seed = (static_cast<Hash64>(format) << 48) ^ (static_cast<Hash64>(width) << 24) ^ height;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    if (rowPitch == rowBytes) return hash64(p, static_cast<size_t>(rowBytes) * rows, seed) | 1;
    Hash64 h = seed;
    for (uint32_t y = 0; y < rows; ++y) h = hash64(p + static_cast<size_t>(y) * rowPitch, rowBytes, h);
    return h | 1;   // never 0: 0 means "no key"
}

ShaderRecord* registerShader(void* shader, const void* bytecode, size_t size, int stage) {
    ShaderRecord* rec = registry().shaders.obtain(shader);
    attachNotifier(shader, Tracked::Shader);
    ShaderKey key = hash64(bytecode, size);
    rec->key = key;
    rec->stage = static_cast<uint8_t>(stage);
    rec->cbMask.store(0x3FFF, std::memory_order_relaxed);
    rec->srvMask.store(0xFFFF, std::memory_order_relaxed);
    applyTable(*rec, shaderTable().find(key));
    rec->alive.store(true, std::memory_order_release);
    // Between missions only the key is kept: the probe's reflection runs on job threads, and there are none then.
    if (jobs::workerCount()) probe::shaderCreated(rec, key, stage, bytecode, size);
    return rec;
}

ResourceRecord* registerBuffer(ID3D11Resource* buffer, const void* descIn, const void* initIn) {
    const auto& desc = *static_cast<const D3D11_BUFFER_DESC*>(descIn);
    const auto* init = static_cast<const D3D11_SUBRESOURCE_DATA*>(initIn);
    bool existed = false;
    ResourceRecord* rec = registry().resources.obtain(buffer, &existed);
    resetRecord(*rec, buffer, 0);
    rec->width = desc.ByteWidth;
    rec->bindFlags = desc.BindFlags;
    rec->usage = desc.Usage;
    rec->cpuAccess = desc.CPUAccessFlags;
    rec->constantBuffer = (desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) != 0;
    const void* data = init ? init->pSysMem : nullptr;
    if (rec->constantBuffer) {
        rec->lock.lock();
        rec->shadow.reset(static_cast<uint8_t*>(_aligned_malloc((static_cast<size_t>(desc.ByteWidth) + 63) & ~static_cast<size_t>(63), 64)));
        if (rec->shadow && data) {
            memcpy(rec->shadow.get(), data, desc.ByteWidth);
            rec->version = 1;
            rec->seenEpoch = contentEpoch();
        }
        rec->lock.unlock();
    } else if (data && desc.Usage != D3D11_USAGE_DYNAMIC) {
        rec->contentKey.store(hash64(data, desc.ByteWidth) | 1, std::memory_order_relaxed);
    }
    attachNotifier(buffer, Tracked::Resource);
    rec->alive.store(true, std::memory_order_release);
    return rec;
}

ResourceRecord* registerTexture2D(ID3D11Resource* tex, const void* descIn, const void* initIn) {
    const auto& desc = *static_cast<const D3D11_TEXTURE2D_DESC*>(descIn);
    const auto* init = static_cast<const D3D11_SUBRESOURCE_DATA*>(initIn);
    ResourceRecord* rec = registry().resources.obtain(tex);
    resetRecord(*rec, tex, 1);
    rec->width = desc.Width;
    rec->height = desc.Height;
    rec->depth = desc.ArraySize;
    rec->mips = desc.MipLevels;
    rec->format = desc.Format;
    rec->samples = desc.SampleDesc.Count ? desc.SampleDesc.Count : 1;
    rec->bindFlags = desc.BindFlags;
    rec->usage = desc.Usage;
    rec->cpuAccess = desc.CPUAccessFlags;
    // The key is the top mip of the first slice: enough to tell textures apart, and a fraction of the bytes.
    if (init && init->pSysMem && desc.Usage != D3D11_USAGE_DYNAMIC)
        rec->contentKey.store(hashTextureLevel(desc.Format, init->pSysMem, init->SysMemPitch, desc.Width, desc.Height), std::memory_order_relaxed);
    attachNotifier(tex, Tracked::Resource);
    rec->alive.store(true, std::memory_order_release);
    return rec;
}

ResourceRecord* registerTexture3D(ID3D11Resource* tex, const void* descIn, const void*) {
    const auto& desc = *static_cast<const D3D11_TEXTURE3D_DESC*>(descIn);
    ResourceRecord* rec = registry().resources.obtain(tex);
    resetRecord(*rec, tex, 2);
    rec->width = desc.Width;
    rec->height = desc.Height;
    rec->depth = desc.Depth;
    rec->mips = desc.MipLevels;
    rec->format = desc.Format;
    rec->bindFlags = desc.BindFlags;
    rec->usage = desc.Usage;
    rec->cpuAccess = desc.CPUAccessFlags;
    attachNotifier(tex, Tracked::Resource);
    rec->alive.store(true, std::memory_order_release);
    return rec;
}

ResourceRecord* resourceRecord(ID3D11Resource* resource) {
    if (!resource) return nullptr;
    if (ResourceRecord* rec = liveResource(resource)) return rec;
    // No record, or the record of an object that died at this address: created while the hooks were out
    // (or by DXGI). Ask the object what it is. No content key is possible.
    g_madeAtBind.fetch_add(1, std::memory_order_relaxed);
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    resource->GetType(&dim);
    if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) {
        D3D11_BUFFER_DESC desc{};
        static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);
        return registerBuffer(resource, &desc, nullptr);
    }
    if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
        D3D11_TEXTURE2D_DESC desc{};
        static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
        return registerTexture2D(resource, &desc, nullptr);
    }
    if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE3D) {
        D3D11_TEXTURE3D_DESC desc{};
        static_cast<ID3D11Texture3D*>(resource)->GetDesc(&desc);
        return registerTexture3D(resource, &desc, nullptr);
    }
    return nullptr;
}

ViewRecord* registerView(void* view, ID3D11Resource* resource) {
    ViewRecord* v = registry().views.obtain(view);
    attachNotifier(view, Tracked::View);
    v->resource = resource;
    v->rec = resourceRecord(resource);
    v->alive.store(true, std::memory_order_release);
    return v;
}

ViewRecord* viewRecord(ID3D11View* view) {
    if (!view) return nullptr;
    if (ViewRecord* v = findFast(registry().views, view); v && v->alive.load(std::memory_order_relaxed)) return v;
    g_madeAtBind.fetch_add(1, std::memory_order_relaxed);
    ID3D11Resource* resource = nullptr;
    view->GetResource(&resource);
    ViewRecord* v = registerView(view, resource);
    if (resource) resource->Release();
    return v;
}

void registerQuery(void* query, uint32_t type, bool predicate) {
    QueryRecord* q = registry().queries.obtain(query);
    attachNotifier(query, Tracked::Query);
    q->alive.store(true, std::memory_order_release);
    q->type = type;
    q->predicate = predicate;
    q->tainted.store(false, std::memory_order_relaxed);
    q->lastGood.store(0, std::memory_order_relaxed);
}

void registerLayout(void* layout, const void* elementsIn, uint32_t count) {
    const auto* elements = static_cast<const D3D11_INPUT_ELEMENT_DESC*>(elementsIn);
    std::vector<InputElement> parsed;
    parsed.reserve(count);
    uint32_t nextOffset[D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT] = {};
    Hash64 h = count;
    for (uint32_t i = 0; i < count; ++i) {
        const D3D11_INPUT_ELEMENT_DESC& e = elements[i];
        InputElement out;
        out.semantic = e.SemanticName ? e.SemanticName : "";
        out.semanticIndex = e.SemanticIndex;
        out.format = e.Format;
        out.slot = e.InputSlot < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT ? e.InputSlot : 0;
        out.offset = e.AlignedByteOffset == D3D11_APPEND_ALIGNED_ELEMENT ? ((nextOffset[out.slot] + 3) & ~3u) : e.AlignedByteOffset;
        out.perInstance = e.InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA;
        out.stepRate = e.InstanceDataStepRate;
        nextOffset[out.slot] = out.offset + formatBytes(e.Format);
        h = hash64(out.semantic.data(), out.semantic.size(), h);
        const uint32_t fields[6] = {out.semanticIndex, out.format, out.slot, out.offset, out.perInstance ? 1u : 0u, out.stepRate};
        h = hash64(fields, sizeof(fields), h);
        parsed.push_back(std::move(out));
    }
    uint32_t id;
    {
        LayoutStore& store = layoutStore();
        std::lock_guard<std::mutex> guard(store.lock);
        auto it = store.idByHash.find(h);
        if (it != store.idByHash.end()) {
            id = it->second;
        } else {
            store.layouts.push_back(std::move(parsed));
            id = static_cast<uint32_t>(store.layouts.size());
            store.idByHash.emplace(h, id);
        }
    }
    IdRecord* rec = registry().layouts.obtain(layout);
    attachNotifier(layout, Tracked::Layout);
    rec->id.store(id, std::memory_order_release);
}

void registerState(void* state, int kind, const void* desc, size_t descSize) {
    Hash64 h = hash64(desc, descSize, static_cast<Hash64>(kind) + 1);
    uint32_t id;
    {
        StateStore& store = stateStore();
        std::lock_guard<std::mutex> guard(store.lock);
        auto it = store.idByHash.find(h);
        if (it != store.idByHash.end()) {
            id = it->second;
        } else {
            const uint8_t* bytes = static_cast<const uint8_t*>(desc);
            store.descs.emplace_back(bytes, bytes + descSize);
            id = static_cast<uint32_t>(store.descs.size());
            store.idByHash.emplace(h, id);
        }
    }
    IdRecord* rec = registry().states.obtain(state);
    attachNotifier(state, Tracked::State);
    rec->id.store(id, std::memory_order_release);
}

uint32_t idOf(const PtrMap<IdRecord>& map, const void* object) {
    if (!object) return 0;
    const IdRecord* r = findFast(map, object);
    return r ? r->id.load(std::memory_order_relaxed) : 0;
}

void markBackBuffer(ID3D11Resource* tex) {
    if (!tex) return;
    // Always re-read the size: DXGI makes back buffers without going through CreateTexture2D, and a
    // resize can put a new one at an old address.
    D3D11_TEXTURE2D_DESC desc{};
    static_cast<ID3D11Texture2D*>(tex)->GetDesc(&desc);
    ResourceRecord* rec = registry().resources.find(tex);
    if (rec && rec->alive.load(std::memory_order_acquire) && rec->kind == 1) {
        // Same living object: registering it again would replace its destroy notifier, which reports a destruction.
        rec->width = desc.Width;
        rec->height = desc.Height;
        rec->format = desc.Format;
        rec->samples = desc.SampleDesc.Count ? desc.SampleDesc.Count : 1;
    } else {
        rec = registerTexture2D(tex, &desc, nullptr);
    }
    rec->backBuffer = true;
}

void refreshShaderRoles() {
    ShaderTable& table = shaderTable();
    registry().shaders.forEach([&](const void*, ShaderRecord& rec) { applyTable(rec, table.find(rec.key)); });
}

uint64_t recordsMadeAtBind() { return g_madeAtBind.load(std::memory_order_relaxed); }

}  // namespace rtg::hook

namespace rtg {
bool inputLayout(uint32_t id, std::vector<InputElement>& out) {
    auto& store = hook::layoutStore();
    std::lock_guard<std::mutex> guard(store.lock);
    if (id == 0 || id > store.layouts.size()) return false;
    out = store.layouts[id - 1];
    return true;
}

bool stateDesc(uint32_t id, void* out, size_t outSize) {
    auto& store = hook::stateStore();
    std::lock_guard<std::mutex> guard(store.lock);
    if (id == 0 || id > store.descs.size() || store.descs[id - 1].size() != outSize || !out) return false;
    memcpy(out, store.descs[id - 1].data(), outSize);
    return true;
}
}  // namespace rtg
