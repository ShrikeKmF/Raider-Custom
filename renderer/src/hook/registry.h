// What the hooks know about Arma's D3D11 objects, keyed by object address.
// Lookups are lock-free (core/ptr_map.h). Records are filled when the object is created; an object
// created before the hooks went in gets a record the first time it is bound, without a content key.
#pragma once
#include "core/types.h"
#include "core/ptr_map.h"
#include "capture/frame_data.h"
#include <atomic>
#include <memory>
#include <vector>

struct ID3D11Resource;
struct ID3D11View;

namespace rtg::hook {

constexpr uint32_t kCbSlots = 14;     // D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT
constexpr uint32_t kSrvSlots = 16;    // DrawRecord keeps t0..t15

// Every record has a way to know its object died (a destroy notifier, see registry.cpp), and that works
// while the hooks are out as well. A record whose object died says nothing about a new object at the
// same address: use the live*() lookups below, which treat such a record as absent.
struct ShaderRecord {
    std::atomic<bool> alive{false};
    ShaderKey key = 0;
    uint8_t stage = 0;                         // 0 vs 1 ps 2 gs 3 hs 4 ds
    std::atomic<uint8_t> role{0};              // PassKind from shader_table.json; refreshed when the table loads
    std::atomic<uint16_t> cbMask{0x3FFF};      // constant-buffer slots the shader declares (all, until reflection has run)
    std::atomic<uint32_t> srvMask{0xFFFF};     // texture slots the shader declares
    std::atomic<bool> cameraFields{false};     // table names view/proj/viewProj fields for this shader
    // Constant buffers the table names a field in for this shader: bit (16 * stage + slot), stage 0 vs 1 ps 2 gs.
    // These are the only ones copied per draw for the renderer; 0 while the table has no entry.
    std::atomic<uint64_t> tableCb{0};
    // Vertex shaders: the vertex-buffer slot (1..3) of the table's input named "instanceWorld", 0 if none.
    std::atomic<uint8_t> instanceSlot{0};
    // Vertex shaders the table marks "shared": the pixel shader's role is the draw's role when it has one.
    std::atomic<bool> shared{false};
};

constexpr uint32_t kMaxInstanceStreamBytes = 256 * 1024;

struct ResourceRecord {
    void* resource = nullptr;
    uint8_t kind = 0;                 // 0 buffer, 1 texture2D, 2 texture3D
    bool constantBuffer = false;
    bool backBuffer = false;
    std::atomic<bool> alive{false};
    std::atomic<Hash64> contentKey{0};
    uint32_t width = 0;               // ByteWidth for buffers
    uint32_t height = 0, depth = 0, mips = 0, format = 0, samples = 1;
    uint32_t bindFlags = 0, usage = 0, cpuAccess = 0;

    // Depth targets: the frame the texture was first bound as one, and whether it was ever bound together
    // with a colour target. A shadow map never is; the scene's depth buffer is. (Cut-over's skip rule.)
    std::atomic<uint64_t> depthSince{0};
    std::atomic<bool> depthWithColor{false};

    // Constant buffers: latest contents as uploaded through the immediate context.
    // 'shadow' is rewritten on every upload (no allocation); the shared snapshot is made only when a
    // recorded draw needs it, and reused by every draw until the next upload.
    SpinLock lock;                    // deferred-context threads read while the immediate thread writes
    struct AlignedFree { void operator()(uint8_t* p) const noexcept; };
    std::unique_ptr<uint8_t, AlignedFree> shadow;   // 64-byte aligned, width rounded up to 64 bytes
    bool mapped = false;              // under 'lock': Arma is writing into 'shadow' right now (see beginWrite)
    // A shadow whose buffer died while Arma was still writing into it. Kept so that write lands in
    // memory we own; freed when this record next has to keep one (or never: at most one per record).
    std::unique_ptr<uint8_t, AlignedFree> retired;
    uint32_t version = 0, snapshotVersion = 0;   // version 0 = contents never seen (created before the hooks, not yet uploaded)
    std::shared_ptr<const std::vector<uint8_t>> snapshot;
    // An upload went by while contents were not being kept (a probe frame that is not a sample): what is
    // held here is old, and latest() gives nothing until the next upload that is kept.
    std::atomic<bool> missed{false};

    // Vertex buffers that held per-instance data for a recorded draw. From then on their contents are
    // kept like a constant buffer's, in 'shadow': whole-buffer UpdateSubresource, and DISCARD maps on
    // the immediate context (Arma writes into the shadow, Unmap copies the whole buffer on). Any other
    // write (NO_OVERWRITE map, partial update, GPU copy, deferred context, a frame where nothing is
    // kept) sets 'missed', and nothing is handed out until the next write that is seen whole.
    std::atomic<bool> instanceStream{false};
    void keepAsInstanceStream();      // no-op for buffers over kMaxInstanceStreamBytes
    // Bytes [offset, offset + size) of the kept contents; null if they are not known to be current.
    std::shared_ptr<const std::vector<uint8_t>> copyRange(uint64_t offset, uint64_t size);

    // Under 'lock': the value of the registry's content epoch when the contents were last seen whole.
    // The epoch moves on whenever writes may have gone by unseen (recording was off, the hooks were out):
    // what was held before that is then not handed out until it has been written again.
    uint32_t seenEpoch = 0;

    void writeShadow(const void* data, uint32_t size);
    void adopt(const std::shared_ptr<const std::vector<uint8_t>>& contents);   // a deferred upload reached the immediate context
    std::shared_ptr<const std::vector<uint8_t>> latest();
    // A DISCARD map on the immediate context: Arma writes straight into 'shadow' (which still holds the
    // buffer's last contents) between these two, instead of into the driver's memory. While it does,
    // latest() hands out the contents from before the map if they were snapshotted, else nothing; it
    // never reads the shadow. readersElsewhere: other threads may ask during the map (deferred contexts
    // draw), so the snapshot is brought up to date first. Null: no shadow, do not substitute.
    uint8_t* beginWrite(bool readersElsewhere);
    bool endWrite();   // false: the map had already ended (the buffer died while mapped); nothing to carry forward
};

struct ViewRecord {
    std::atomic<bool> alive{false};
    void* resource = nullptr;
    ResourceRecord* rec = nullptr;
};

struct QueryRecord {
    std::atomic<bool> alive{false};
    uint32_t type = 0;                       // D3D11_QUERY
    bool predicate = false;                  // made with CreatePredicate
    std::atomic<bool> tainted{false};        // a draw was skipped inside its Begin/End: its answer is not Arma's any more
    std::atomic<uint64_t> lastGood{0};       // last answer from an untainted run
};

struct IdRecord { std::atomic<uint32_t> id{0}; };   // input layouts and state objects: dense id of their description; 0 again when the object dies

struct Registry {
    PtrMap<ShaderRecord> shaders{4096};
    PtrMap<ResourceRecord> resources{16384};
    PtrMap<ViewRecord> views{16384};
    PtrMap<QueryRecord> queries{1024};
    PtrMap<IdRecord> layouts{512};
    PtrMap<IdRecord> states{512};
};
Registry& registry();

// A small table per thread in front of a PtrMap. The record for an address is made once and is the same
// object for good (nothing is ever removed), so an entry can never go wrong; whether the object is
// alive is the record's to say, as before. Saves the walk through the big shared table on every call.
template <class V>
inline V* findFast(const PtrMap<V>& map, const void* key) {
    struct Entry {
        const void* key;
        const void* map;
        V* value;
    };
    static thread_local Entry table[256];
    const uintptr_t k = reinterpret_cast<uintptr_t>(key);
    Entry& e = table[((k >> 4) ^ (k >> 12)) & 255];
    if (e.key == key && e.map == &map) return e.value;
    V* value = map.find(key);
    if (value) e = Entry{key, &map, value};
    return value;
}

// Writes may have gone by unseen up to now: no buffer contents held from before are handed out again.
void contentsUnseenUntilNow();

inline ResourceRecord* liveResource(const void* object) {
    ResourceRecord* r = object ? findFast(registry().resources, object) : nullptr;
    return r && r->alive.load(std::memory_order_relaxed) ? r : nullptr;
}
inline ShaderRecord* liveShader(const void* object) {
    ShaderRecord* r = object ? findFast(registry().shaders, object) : nullptr;
    return r && r->alive.load(std::memory_order_relaxed) ? r : nullptr;
}
inline QueryRecord* liveQuery(const void* object) {
    QueryRecord* r = object ? registry().queries.find(object) : nullptr;
    return r && r->alive.load(std::memory_order_relaxed) ? r : nullptr;
}

// Creation-time entry points, called by the device hooks. 'desc' types are the D3D11 structs.
ShaderRecord* registerShader(void* shader, const void* bytecode, size_t size, int stage);
ResourceRecord* registerBuffer(ID3D11Resource* buffer, const void* desc, const void* init);
ResourceRecord* registerTexture2D(ID3D11Resource* tex, const void* desc, const void* init);
ResourceRecord* registerTexture3D(ID3D11Resource* tex, const void* desc, const void* init);
ViewRecord* registerView(void* view, ID3D11Resource* resource);
void registerQuery(void* query, uint32_t type, bool predicate);
void registerLayout(void* layout, const void* elements, uint32_t count);
void registerState(void* state, int kind /*0 blend 1 depth 2 raster*/, const void* desc, size_t descSize);

// Bind-time lookups; the slow paths query the object once and make its record.
ResourceRecord* resourceRecord(ID3D11Resource* resource);
ViewRecord* viewRecord(ID3D11View* view);
uint32_t idOf(const PtrMap<IdRecord>& map, const void* object);   // 0 = unknown or null

void markBackBuffer(ID3D11Resource* tex);
// Records made at bind time for objects created while the hooks were not in (before init, or between a
// shutdown and the next init). Once per object; the only allocation a state hook can cause.
uint64_t recordsMadeAtBind();
// Re-reads roles and camera fields from shaderTable() into every ShaderRecord. Call after the table changes.
void refreshShaderRoles();
// Bytes per pixel (or per 4x4 block when blockCompressed) of a DXGI format; 0 if not known here.
uint32_t formatBytes(uint32_t dxgiFormat, bool* blockCompressed = nullptr);
// Hash of one mip level as passed to CreateTexture2D / UpdateSubresource; 0 if the format's layout is not known.
// Row padding is left out so the same pixels give the same key whatever pitch the caller used.
Hash64 hashTextureLevel(uint32_t dxgiFormat, const void* data, uint32_t rowPitch, uint32_t width, uint32_t height);

}  // namespace rtg::hook
