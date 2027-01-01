// Package 5: the capture trial, DLL side.
//
// SQF shows one model alone (createSimpleObject, far from everything, camera on it) at several
// distances. This listener works out which draws belong to the model by comparing against a baseline
// taken just before the model appeared, copies the vertex/index buffers and textures of those draws
// into staging resources on Arma's own D3D11 device, reads them back a couple of frames later without
// ever waiting for the GPU, and hands the bytes to worker threads.
//
// The trial also has to prove four things on a real PC, so each is measured and logged:
//   1. a draw can be matched to its model          (draws seen only while the model is shown)
//   2. every detail level (LOD) can be got         (different draw ranges at different distances)
//   3. textures are captured at full resolution    (texture sizes per distance, and whether still changing)
//   4. data loaded before our hooks is reachable   (resources we never saw created, read back anyway)
//
// Nothing here knows Arma's shaders. Index ranges and shader keys come from the frame snapshot that
// capture/ records; without a matching snapshot the whole index buffer is taken as one piece.
#include "assets/asset_cache.h"
#include "assets/dxgi_formats.h"
#include "assets/mesh_build.h"
#include "capture/frame_data.h"
#include "core/jobs.h"
#include "core/log.h"
#include "hook/hooks.h"
#include "hook/registry.h"
#include "safety/safety.h"
#include "world/map_db.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace rtg::assets {
namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kMaxSteps = 8;
constexpr uint32_t kSlots = 16;
constexpr size_t kMaxTrialDrawsPerFrame = 4096;       // one model is a handful of draws; more means the baseline is wrong
constexpr uint64_t kSnapshotWaitPresents = 3;         // how long a frame waits for its snapshot before ranges are guessed
constexpr uint64_t kReadbackDelayPresents = 2;        // a copy issued in frame N is mapped in frame N+2 or later
constexpr uint64_t kReadbackTimeoutPresents = 600;
constexpr uint64_t kAbandonedPresents = 7200;         // SQF never sent assetEnd (script stopped): give up
constexpr uint64_t kCopyBudgetBytes = 64ull << 20;    // GPU-side copies issued per frame
constexpr uint64_t kReadBudgetBytes = 16ull << 20;    // bytes copied out of mapped staging memory per frame
constexpr uint64_t kMaxResourceBytes = 512ull << 20;
constexpr uint32_t kFormatR16Uint = 57, kFormatR32Uint = 42;
constexpr uint8_t kTopologyTriangleList = 4;

enum class Phase : int { Idle, Baseline, Steps, Copying, Reading, Processing };

struct RawDraw {
    uint32_t drawIndex = 0, step = 0;
    ComPtr<ID3D11Buffer> vb, ib;
    uint32_t vbOffset = 0, stride = 0, ibOffset = 0, ibFormat = 0;
    ComPtr<ID3D11Resource> tex[kSlots];
};

struct PendingFrame {
    uint64_t present = 0;
    std::vector<RawDraw> draws;
};

struct BufferCapture {
    ComPtr<ID3D11Buffer> buffer, staging;
    D3D11_BUFFER_DESC desc{};
    bool preHook = false, usable = false, copied = false, done = false;
    uint64_t copiedAt = 0;
    Hash64 snapshotKey = 0;          // capture/'s content key for the same resource, when it had one
    std::vector<uint8_t> bytes;
};

struct TextureCapture {
    ComPtr<ID3D11Texture2D> texture, staging;
    D3D11_TEXTURE2D_DESC desc{};
    bool preHook = false, usable = false, wanted = false, copied = false, done = false;
    uint64_t copiedAt = 0;
    std::vector<uint8_t> pixels;     // every mip, tight rows
};

struct PieceKey {
    void* vb = nullptr;
    void* ib = nullptr;
    uint32_t start = 0, count = 0;
    int32_t baseVertex = 0;
    bool rangeKnown = false;
    bool operator<(const PieceKey& o) const {
        return std::tie(vb, ib, start, count, baseVertex, rangeKnown) < std::tie(o.vb, o.ib, o.start, o.count, o.baseVertex, o.rangeKnown);
    }
};

struct Piece {
    PieceKey key;
    bool indexed = true;
    uint32_t vbOffset = 0, stride = 0, ibOffset = 0, ibFormat = 0;
    uint32_t stepMask = 0, passKind = 0, inputLayoutId = 0;
    uint8_t topology = kTopologyTriangleList;
    bool topologyKnown = false;
    ShaderKey vs = 0, ps = 0;
    void* tex[kSlots] = {};          // textures bound the last time the piece was drawn (nearest step wins)
};

// Everything a finished trial hands to the worker: plain bytes, no D3D objects.
struct Capture {
    std::string model;
    uint32_t steps = 0, baselineFrames = 0;
    uint32_t drawsPerStep[kMaxSteps] = {};
    uint64_t texelsPerStep[kMaxSteps] = {};
    bool texturesStillChanging = false;
    uint32_t framesMatched = 0, framesGuessed = 0;
    std::vector<Piece> pieces;
    std::unordered_map<void*, BufferCapture> buffers;
    std::unordered_map<void*, TextureCapture> textures;
};

// What a reset takes out of the listener. D3D references are never dropped while the listener's
// mutex is held: a final Release runs Arma's (hooked) Release, which calls back into
// onResourceReleased. So everything is moved in here under the lock and destroyed after it.
struct Trash {
    std::unique_ptr<Capture> cap;
    std::vector<RawDraw> draws;
    std::deque<PendingFrame> pending;
};

std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(static_cast<unsigned char>(c) < 0x20 ? ' ' : c);
    }
    return out;
}

template <class T> std::string joinArray(const T* values, uint32_t count) {
    std::string out = "[";
    for (uint32_t i = 0; i < count; ++i) {
        if (i) out += ",";
        out += std::to_string(values[i]);
    }
    return out + "]";
}

// ---- worker side -------------------------------------------------------------------------------

struct BuiltPiece {
    MeshData mesh;
    MaterialRecord material;
    ModelPiece piece;
    bool positionsKnown = false;
};

// Cuts one piece's vertices and indices out of the captured buffers. False = not usable (logged).
bool extractPiece(const Capture& cap, const Piece& p, const std::unordered_map<void*, Hash64>& bufferKeys, BuiltPiece& out) {
    const auto vbIt = cap.buffers.find(p.key.vb);
    if (vbIt == cap.buffers.end() || vbIt->second.bytes.empty() || p.stride == 0) return false;
    const std::vector<uint8_t>& vb = vbIt->second.bytes;
    if (p.topologyKnown && p.topology != kTopologyTriangleList) return false;   // strips, lines, patches: not static model geometry we handle

    std::vector<uint32_t> indices;
    // keyCount: the count as the draw gave it, so meshKeyForDraw() arrives at the same key.
    uint32_t start = p.key.start, count = p.key.count, keyCount = p.key.count;
    Hash64 ibKey = 0;
    if (p.indexed) {
        const auto ibIt = cap.buffers.find(p.key.ib);
        if (ibIt == cap.buffers.end() || ibIt->second.bytes.empty()) return false;
        const std::vector<uint8_t>& ib = ibIt->second.bytes;
        const uint32_t indexSize = p.ibFormat == kFormatR16Uint ? 2u : (p.ibFormat == kFormatR32Uint ? 4u : 0u);
        if (indexSize == 0 || p.ibOffset > ib.size()) return false;
        const uint64_t available = (ib.size() - p.ibOffset) / indexSize;
        if (!p.key.rangeKnown) { start = 0; count = static_cast<uint32_t>(std::min<uint64_t>(available, UINT32_MAX)); }
        if (static_cast<uint64_t>(start) + count > available) return false;
        keyCount = count;
        count -= count % 3;
        if (count == 0) return false;
        indices.resize(count);
        const uint8_t* src = ib.data() + p.ibOffset + static_cast<size_t>(start) * indexSize;
        for (uint32_t i = 0; i < count; ++i) {
            if (indexSize == 2) { uint16_t v; std::memcpy(&v, src + i * 2u, 2); indices[i] = v; }
            else std::memcpy(&indices[i], src + static_cast<size_t>(i) * 4u, 4);
        }
        ibKey = bufferKeys.at(p.key.ib);
    } else {
        if (!p.key.rangeKnown) return false;   // a non-indexed draw without its vertex range tells us nothing
        keyCount = count;
        count -= count % 3;
        if (count == 0) return false;
        indices.resize(count);
        for (uint32_t i = 0; i < count; ++i) indices[i] = start + i;
    }

    // Keep only the vertices this piece uses, rebased to zero.
    const auto [minIt, maxIt] = std::minmax_element(indices.begin(), indices.end());
    const int64_t first = static_cast<int64_t>(*minIt) + p.key.baseVertex;
    const int64_t last = static_cast<int64_t>(*maxIt) + p.key.baseVertex;
    if (first < 0 || p.vbOffset > vb.size()) return false;
    const uint64_t vertexBytesEnd = p.vbOffset + (static_cast<uint64_t>(last) + 1) * p.stride;
    if (vertexBytesEnd > vb.size()) return false;
    const uint32_t minIndex = *minIt;
    for (uint32_t& i : indices) i -= minIndex;

    MeshData& m = out.mesh;
    m.vertexStride = p.stride;
    const uint8_t* vsrc = vb.data() + p.vbOffset + static_cast<size_t>(first) * p.stride;
    m.vertices.assign(vsrc, vsrc + static_cast<size_t>(last - first + 1) * p.stride);
    m.indices = std::move(indices);
    m.lods.push_back({0, count, 0.0f});
    m.inputLayoutId = p.inputLayoutId;
    m.key = meshKeyFor(bufferKeys.at(p.key.vb), ibKey, p.vbOffset, p.stride, start, keyCount, p.key.baseVertex);
    out.piece.mesh = m.key;
    out.piece.stepMask = p.stepMask;
    out.piece.triangles = count / 3;
    out.piece.passKind = p.passKind;
    return true;
}

// Runs on a worker. Returns the JSON summary of what the trial proved.
std::string processCapture(Capture& cap) {
    // Checked again here, before a single piece or texture is stored: the blocklist can gain a prefix
    // (ebo_blocklist.txt is read again at mission start) between the trial's start and this point.
    // Textures have no path of their own; they are judged by the model that was on screen.
    if (isEncryptedModelPath(cap.model)) {
        RTG_LOGW("trial", "%s: encrypted content, capture thrown away", cap.model.c_str());
        return "{\"model\":\"" + jsonEscape(cap.model) + "\",\"ok\":false,\"error\":\"encrypted content\"}";
    }
    std::unordered_map<void*, Hash64> bufferKeys;
    uint32_t keyAgree = 0, keyDisagree = 0, keyMissing = 0, preHookBuffers = 0, preHookBuffersRead = 0;
    for (auto& kv : cap.buffers) {
        BufferCapture& b = kv.second;
        // The same key the hooks give a buffer when they see it created (hook/registry.cpp): hash of all its bytes, never 0.
        bufferKeys[kv.first] = b.bytes.empty() ? 0 : (hash64(b.bytes.data(), b.bytes.size()) | 1);
        if (b.preHook) { ++preHookBuffers; if (!b.bytes.empty()) ++preHookBuffersRead; }
        if (b.bytes.empty()) continue;
        if (b.snapshotKey == 0) ++keyMissing;
        else if (b.snapshotKey == bufferKeys[kv.first]) ++keyAgree;
        else ++keyDisagree;
    }

    // Textures: stored exactly as captured (BC formats stay compressed), keyed by content.
    std::unordered_map<void*, TextureKey> textureKeys;
    uint32_t texturesStored = 0, texturesSkipped = 0, preHookTextures = 0, preHookTexturesRead = 0, largestW = 0, largestH = 0;
    for (auto& kv : cap.textures) {
        TextureCapture& t = kv.second;
        if (!t.wanted) continue;
        if (t.preHook) { ++preHookTextures; if (!t.pixels.empty()) ++preHookTexturesRead; }
        if (t.pixels.empty()) { ++texturesSkipped; continue; }
        TextureData data;
        data.width = t.desc.Width; data.height = t.desc.Height; data.mips = t.desc.MipLevels; data.format = static_cast<uint32_t>(t.desc.Format);
        // The hooks' own texture key (top mip only, hook/registry.h), so MaterialRecord::textures can be
        // compared with DrawRecord::srvKey of a live draw. The pixels start with the top mip, tight rows.
        const FormatSize fs = formatSize(data.format);
        uint32_t rowBytes = 0, rows = 0;
        mipLayout(fs, data.width, data.height, 0, rowBytes, rows);
        data.key = hook::hashTextureLevel(data.format, t.pixels.data(), rowBytes, data.width, data.height);
        if (data.key == 0) { ++texturesSkipped; continue; }   // a format the hooks do not key
        data.pixels = std::move(t.pixels);
        textureKeys[kv.first] = data.key;
        if (static_cast<uint64_t>(data.width) * data.height > static_cast<uint64_t>(largestW) * largestH) { largestW = data.width; largestH = data.height; }
        assetCache().storeTexture(std::move(data));
        ++texturesStored;
    }

    // Arma's own LODs were seen when the set of pieces drawn changes with distance.
    uint32_t piecesPerStep[kMaxSteps] = {}, trianglesPerStep[kMaxSteps] = {};
    std::vector<BuiltPiece> built;
    uint32_t piecesDropped = 0, rangesGuessed = 0;
    for (const Piece& p : cap.pieces) {
        BuiltPiece b;
        if (!p.key.rangeKnown) ++rangesGuessed;
        if (!extractPiece(cap, p, bufferKeys, b)) { ++piecesDropped; continue; }
        for (uint32_t s = 0; s < cap.steps; ++s) {
            if (p.stepMask & (1u << s)) { ++piecesPerStep[s]; trianglesPerStep[s] += b.piece.triangles; }
        }
        b.material.vs = p.vs; b.material.ps = p.ps; b.material.inputLayoutId = p.inputLayoutId;
        for (uint32_t slot = 0; slot < kSlots; ++slot) {
            const auto it = textureKeys.find(p.tex[slot]);
            b.material.textures[slot] = it == textureKeys.end() ? 0 : it->second;
        }
        b.material.key = materialKeyOf(b.material);
        b.mesh.material = b.material.key;
        b.piece.material = b.material.key;
        built.push_back(std::move(b));
    }
    uint32_t firstMask = 0;
    bool armaLodsSeen = false;
    for (const BuiltPiece& b : built) {
        if (firstMask == 0) firstMask = b.piece.stepMask;
        else if (b.piece.stepMask != firstMask) armaLodsSeen = true;
    }
    const uint32_t allSteps = cap.steps >= 32 ? UINT32_MAX : ((1u << cap.steps) - 1);
    if (!built.empty() && firstMask != allSteps) armaLodsSeen = true;

    // Bounds, LODs and meshlets: independent per piece, so spread over the workers.
    std::atomic<uint32_t> generatedLods{0}, positionsKnown{0}, meshlets{0};
    if (!built.empty()) jobs::parallelFor(static_cast<uint32_t>(built.size()), 1, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i) {
            BuiltPiece& b = built[i];
            const PositionLayout layout = positionLayoutFor(b.material.vs, b.mesh.vertexStride);
            if (layout.valid) positionsKnown.fetch_add(1);
            computeBounds(b.mesh, layout);
            if (!armaLodsSeen) generatedLods.fetch_add(generateLods(b.mesh, layout));
            meshlets.fetch_add(buildMeshlets(b.mesh, layout));
        }
    });
    // TODO(package 5, later): bake flat billboards ("impostors") for distant trees. Needs the renderer
    // to draw the cached model from several sides first, so it belongs after package 6.

    ModelRecord record;
    record.path = cap.model;
    record.steps = cap.steps;
    record.armaLodsSeen = armaLodsSeen;
    for (BuiltPiece& b : built) {
        record.pieces.push_back(b.piece);
        assetCache().storeMaterial(b.material);
        assetCache().storeMesh(std::move(b.mesh));
    }
    const bool ok = !record.pieces.empty();
    const size_t pieceCount = record.pieces.size();
    if (ok) assetCache().bindModelRecord(std::move(record));
    else assetCache().markModelFailed(cap.model);
    assetCache().flush();

    bool everyStepDrew = cap.steps > 0;
    for (uint32_t s = 0; s < cap.steps; ++s) everyStepDrew = everyStepDrew && cap.drawsPerStep[s] > 0;
    char tail[768];
    snprintf(tail, sizeof(tail),
             "\"pieces\":%zu,\"piecesDropped\":%u,\"framesWithRanges\":%u,\"framesGuessed\":%u,\"rangesGuessed\":%u,"
             "\"keyAgree\":%u,\"keyDisagree\":%u,\"keyMissing\":%u,"
             "\"armaLodsSeen\":%s,\"generatedLods\":%u,\"meshlets\":%u,\"positionLayoutKnown\":%u,"
             "\"textures\":%u,\"texturesSkipped\":%u,\"texturesStillChanging\":%s,\"largestTexture\":\"%ux%u\","
             "\"preHookBuffers\":%u,\"preHookBuffersRead\":%u,\"preHookTextures\":%u,\"preHookTexturesRead\":%u",
             pieceCount, piecesDropped, cap.framesMatched, cap.framesGuessed, rangesGuessed, keyAgree, keyDisagree, keyMissing,
             armaLodsSeen ? "true" : "false", generatedLods.load(), meshlets.load(), positionsKnown.load(),
             texturesStored, texturesSkipped, cap.texturesStillChanging ? "true" : "false", largestW, largestH,
             preHookBuffers, preHookBuffersRead, preHookTextures, preHookTexturesRead);
    std::string json = "{\"model\":\"" + jsonEscape(cap.model) + "\",\"ok\":" + (ok ? "true" : "false") +
                       ",\"steps\":" + std::to_string(cap.steps) + ",\"baselineFrames\":" + std::to_string(cap.baselineFrames) +
                       ",\"everyStepDrew\":" + (everyStepDrew ? "true" : "false") +
                       ",\"drawsPerStep\":" + joinArray(cap.drawsPerStep, cap.steps) +
                       ",\"piecesPerStep\":" + joinArray(piecesPerStep, cap.steps) +
                       ",\"trianglesPerStep\":" + joinArray(trianglesPerStep, cap.steps) +
                       ",\"texelsPerStep\":" + joinArray(cap.texelsPerStep, cap.steps) + "," + tail + "}";
    RTG_LOGI("trial", "%s", json.c_str());
    // The four proofs in plain words, for whoever reads the log on the test PC.
    RTG_LOGI("trial", "1 draw-to-model: %s (%zu pieces, ranges from snapshot in %u frames, guessed in %u)",
             ok && everyStepDrew ? "yes" : "NO", pieceCount, cap.framesMatched, cap.framesGuessed);
    RTG_LOGI("trial", "2 detail levels: %s", armaLodsSeen ? "Arma's own LODs seen (pieces differ by distance)"
                                                            : "same pieces at every distance; LODs generated where positions are known");
    RTG_LOGI("trial", "3 textures: %u stored, largest %ux%u, %s", texturesStored, largestW, largestH,
             cap.texturesStillChanging ? "STILL CHANGING at the end (hold the nearest step longer)" : "sizes settled before the end");
    RTG_LOGI("trial", "4 loaded before the hooks: %u of %u buffers and %u of %u textures read back",
             preHookBuffersRead, preHookBuffers, preHookTexturesRead, preHookTextures);
    return json;
}

// ---- Arma side ---------------------------------------------------------------------------------

class TrialListener final : public hook::Listener {
public:
    bool begin(const std::string& rawModel) {
        const std::string model = normaliseModelPath(rawModel);
        if (model.empty() || !safety::active()) return false;
        if (isEncryptedModelPath(model)) {
            RTG_LOGW("trial", "%s refused: encrypted content is never captured", model.c_str());
            return false;
        }
        Trash trash;   // declared before the lock: destroyed after it is released
        std::lock_guard<std::mutex> lock(mu_);
        const Phase phase = phase_.load();
        if (phase == Phase::Idle) {
            resetLocked(trash);
            cap_ = std::make_unique<Capture>();
            cap_->model = model;
            startedAt_ = presents_;
            phase_.store(Phase::Baseline);
            return true;
        }
        if ((phase == Phase::Baseline || phase == Phase::Steps) && cap_ && cap_->model == model) {
            if (phase == Phase::Baseline) {
                if (cap_->baselineFrames < 3) RTG_LOGW("trial", "%s: only %u baseline frames; other draws may be mistaken for the model", model.c_str(), cap_->baselineFrames);
                step_ = 0;
                phase_.store(Phase::Steps);
            } else if (step_ + 1 < kMaxSteps) {
                ++step_;
            }
            cap_->steps = step_ + 1;
            return true;
        }
        return false;   // another model's trial is running or being processed
    }

    void end(const std::string& rawModel) {
        const std::string model = normaliseModelPath(rawModel);
        Trash trash;
        std::lock_guard<std::mutex> lock(mu_);
        const Phase phase = phase_.load();
        if (!cap_ || cap_->model != model || (phase != Phase::Baseline && phase != Phase::Steps)) return;
        if (phase == Phase::Baseline) {
            // SQF could not show the model (createSimpleObject failed): take it out of the queue,
            // or "assetNext" would offer it for ever.
            RTG_LOGW("trial", "%s: ended before the model was shown; nothing captured", model.c_str());
            resetLocked(trash);
            phase_.store(Phase::Idle);
            assetCache().markModelFailed(model);
            assetCache().flush();
            return;
        }
        cap_->texturesStillChanging = presents_ - lastTexelChange_ < 10;
        endedAt_ = presents_;
        phase_.store(Phase::Copying);
    }

    // "shutdown" in the middle of a trial: let go of every D3D object now. A capture already with a
    // worker holds plain memory only and finishes by itself.
    void abort() {
        Trash trash;
        std::lock_guard<std::mutex> lock(mu_);
        const Phase phase = phase_.load();
        if (phase == Phase::Idle || phase == Phase::Processing) return;
        RTG_LOGW("trial", "%s: abandoned (shutdown)", cap_ ? cap_->model.c_str() : "trial");
        resetLocked(trash);
        phase_.store(Phase::Idle);
    }

    bool busy() const { return phase_.load() != Phase::Idle; }

    std::string lastResult() {
        std::lock_guard<std::mutex> lock(resultMu_);
        return lastResult_.empty() ? std::string("{}") : lastResult_;
    }

    // ---- hook::Listener ----

    void onResourceCreated(void* resource, int, const void*, const void*) override {
        if (!resource) return;
        try {
            std::lock_guard<std::mutex> lock(createdMu_);
            created_.insert(resource);
        } catch (...) {
            // Out of memory: the "loaded before the hooks" count becomes an overestimate, nothing else.
        }
    }

    void onResourceReleased(void* resource) override {
        if (!resource) return;
        {
            std::lock_guard<std::mutex> lock(createdMu_);
            created_.erase(resource);
        }
        const Phase phase = phase_.load(std::memory_order_relaxed);
        if (phase == Phase::Baseline || phase == Phase::Steps) {
            // The address may be reused by a new resource, which must not inherit "was in the baseline".
            // Its own small mutex, never held while anything is released, so this is safe to arrive at
            // from a Release made anywhere in this file.
            std::lock_guard<std::mutex> lock(baselineMu_);
            baseline_.erase(resource);
        }
    }

    uint32_t interests() const override {
        return hook::InterestPresent | hook::InterestDraw | hook::InterestResourceCreated | hook::InterestResourceReleased;
    }

    bool onDraw(ID3D11DeviceContext* ctx, uint32_t drawIndexInFrame) override {
        const Phase phase = phase_.load(std::memory_order_relaxed);
        if ((phase != Phase::Baseline && phase != Phase::Steps) || !ctx) return true;
        try {
            recordDraw(ctx, drawIndexInFrame);
        } catch (...) {
            fail("exception while recording a draw");
        }
        return true;
    }

    void onPresentBegin(IDXGISwapChain*) override {
        if (phase_.load(std::memory_order_relaxed) == Phase::Idle) return;
        try {
            present();
        } catch (...) {
            fail("exception in the present step");
        }
    }

private:
    void resetLocked(Trash& trash) {
        trash.cap = std::move(cap_);
        trash.draws.insert(trash.draws.end(), std::make_move_iterator(frameDraws_.begin()), std::make_move_iterator(frameDraws_.end()));
        frameDraws_.clear();
        for (PendingFrame& f : pending_) trash.pending.push_back(std::move(f));
        pending_.clear();
        pieces_.clear();
        {
            std::lock_guard<std::mutex> lock(baselineMu_);
            baseline_.clear();
        }
        step_ = 0;
        copyListBuilt_ = false;
        lastTexelChange_ = 0;
    }

    // Any failure ends the trial and leaves the renderer alone: a failed capture is not a reason to switch it off.
    void fail(const char* why) {
        RTG_LOGE("trial", "%s: trial abandoned", why);
        Trash trash;
        std::lock_guard<std::mutex> lock(mu_);
        if (phase_.load() == Phase::Processing) return;   // the worker owns the data now
        resetLocked(trash);
        phase_.store(Phase::Idle);
    }

    void recordDraw(ID3D11DeviceContext* ctx, uint32_t drawIndex) {
        RawDraw d;
        d.drawIndex = drawIndex;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        UINT ibOffset = 0, stride = 0, vbOffset = 0;
        ctx->IAGetIndexBuffer(d.ib.GetAddressOf(), &format, &ibOffset);
        ctx->IAGetVertexBuffers(0, 1, d.vb.GetAddressOf(), &stride, &vbOffset);
        if (!d.vb) return;
        d.ibFormat = static_cast<uint32_t>(format);
        d.ibOffset = ibOffset; d.stride = stride; d.vbOffset = vbOffset;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const Phase phase = phase_.load();
            // d's references are dropped only after this block: it was declared before the lock.
            if (phase != Phase::Baseline && phase != Phase::Steps) return;
            {
                std::lock_guard<std::mutex> baselineLock(baselineMu_);
                if (phase == Phase::Baseline) {
                    baseline_.insert(d.vb.Get());
                    if (d.ib) baseline_.insert(d.ib.Get());
                    return;
                }
                const bool vbNew = baseline_.find(d.vb.Get()) == baseline_.end();
                const bool ibNew = d.ib && baseline_.find(d.ib.Get()) == baseline_.end();
                if (!vbNew && !ibNew) return;
            }
            if (frameDraws_.size() >= kMaxTrialDrawsPerFrame) return;
            d.step = step_;
        }
        // Only the model's own draws get this far, so the extra state queries cost next to nothing.
        ID3D11ShaderResourceView* views[kSlots] = {};
        ctx->PSGetShaderResources(0, kSlots, views);
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (!views[i]) continue;
            views[i]->GetResource(d.tex[i].GetAddressOf());
            views[i]->Release();
        }
        std::lock_guard<std::mutex> lock(mu_);
        if (phase_.load() == Phase::Steps) frameDraws_.push_back(std::move(d));
    }

    bool createdAfterHook(void* resource) {
        std::lock_guard<std::mutex> lock(createdMu_);
        return created_.find(resource) != created_.end();
    }

    void noteBufferLocked(ID3D11Buffer* buffer, Hash64 snapshotKey) {
        if (!buffer) return;
        BufferCapture& b = cap_->buffers[buffer];
        if (snapshotKey != 0) b.snapshotKey = snapshotKey;
        if (b.buffer) return;
        b.buffer = buffer;
        buffer->GetDesc(&b.desc);
        b.preHook = !createdAfterHook(buffer);
        // A buffer rewritten every frame holds no model; everything else is copyable as it is.
        b.usable = b.desc.Usage != D3D11_USAGE_DYNAMIC && b.desc.ByteWidth > 0 && b.desc.ByteWidth <= kMaxResourceBytes;
    }

    TextureCapture* noteTextureLocked(ID3D11Resource* resource) {
        if (!resource) return nullptr;
        auto it = cap_->textures.find(resource);
        if (it != cap_->textures.end()) return &it->second;
        TextureCapture t;
        D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
        resource->GetType(&dim);
        if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D && SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(t.texture.GetAddressOf())))) {
            t.texture->GetDesc(&t.desc);
            const FormatSize fs = formatSize(static_cast<uint32_t>(t.desc.Format));
            // Render targets and depth buffers bound as inputs (shadow maps, reflections) are not model textures.
            const bool isTarget = (t.desc.BindFlags & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL)) != 0;
            t.usable = !isTarget && fs.blockDim != 0 && t.desc.ArraySize == 1 && t.desc.SampleDesc.Count == 1 && t.desc.MipLevels > 0;
        }
        t.preHook = !createdAfterHook(resource);
        return &cap_->textures.emplace(resource, std::move(t)).first->second;
    }

    // Turns one recorded frame into pieces. snap is the capture/ snapshot of the same frame, or null
    // when none matched in time (then the draw range is unknown and the whole index buffer is taken).
    void resolveFrameLocked(PendingFrame& frame, const FrameSnapshot* snap) {
        if (snap) ++cap_->framesMatched; else ++cap_->framesGuessed;
        std::unordered_set<void*> frameTextures;
        uint64_t texels = 0;
        uint32_t step = 0;
        for (RawDraw& raw : frame.draws) {
            step = raw.step;
            ++cap_->drawsPerStep[raw.step];
            const DrawRecord* rec = snap ? &snap->draws[raw.drawIndex] : nullptr;
            PieceKey key;
            key.vb = raw.vb.Get();
            key.ib = raw.ib.Get();
            if (rec) {
                key.rangeKnown = true;
                key.start = raw.ib ? rec->startIndex : rec->startVertex;
                key.count = raw.ib ? rec->indexCount : rec->vertexCount;
                key.baseVertex = raw.ib ? static_cast<int32_t>(rec->baseVertex) : 0;
            }
            Piece& p = pieces_[key];
            p.key = key;
            p.indexed = raw.ib != nullptr;
            p.vbOffset = raw.vbOffset; p.stride = raw.stride; p.ibOffset = raw.ibOffset; p.ibFormat = raw.ibFormat;
            p.stepMask |= 1u << raw.step;
            if (rec) {
                p.vs = rec->shaders.vs; p.ps = rec->shaders.ps;
                p.inputLayoutId = rec->inputLayoutId;
                p.topology = rec->topology; p.topologyKnown = true;
                if (rec->passIndex < snap->passes.size()) p.passKind = static_cast<uint32_t>(snap->passes[rec->passIndex].kind);
            }
            noteBufferLocked(raw.vb.Get(), rec ? rec->vb[0].contentKey : 0);
            noteBufferLocked(raw.ib.Get(), rec ? rec->ib.contentKey : 0);
            for (uint32_t slot = 0; slot < kSlots; ++slot) {
                p.tex[slot] = raw.tex[slot].Get();
                const TextureCapture* t = noteTextureLocked(raw.tex[slot].Get());
                if (t && t->usable && frameTextures.insert(raw.tex[slot].Get()).second) texels += static_cast<uint64_t>(t->desc.Width) * t->desc.Height;
            }
        }
        if (!frame.draws.empty() && cap_->texelsPerStep[step] != texels) {
            // Arma streams texture detail in over time; the trial wants the sizes to have settled.
            cap_->texelsPerStep[step] = texels;
            lastTexelChange_ = presents_;
        }
    }

    static bool snapshotMatches(const PendingFrame& frame, const FrameSnapshot& snap) {
        for (const RawDraw& raw : frame.draws) {
            if (raw.drawIndex >= snap.draws.size()) return false;
            const DrawRecord& rec = snap.draws[raw.drawIndex];
            const uint64_t want = reinterpret_cast<uint64_t>(raw.ib ? static_cast<void*>(raw.ib.Get()) : static_cast<void*>(raw.vb.Get()));
            if ((raw.ib ? rec.ib.resourceId : rec.vb[0].resourceId) != want) return false;
        }
        return true;
    }

    // Resolved frames go into trash (they hold D3D references; see Trash).
    void resolvePendingLocked(bool force, Trash& trash) {
        const std::shared_ptr<const FrameSnapshot> snap = frameExchange().latest();
        while (!pending_.empty()) {
            PendingFrame& frame = pending_.front();
            if (snap && snapshotMatches(frame, *snap)) resolveFrameLocked(frame, snap.get());
            else if (force || presents_ - frame.present >= kSnapshotWaitPresents) resolveFrameLocked(frame, nullptr);
            else break;
            trash.pending.push_back(std::move(frame));
            pending_.pop_front();
        }
    }

    void present() {
        Trash trash;                     // destroyed after the lock below is released
        std::shared_ptr<Capture> done;   // a finished capture on its way to a worker
        std::unique_lock<std::mutex> lock(mu_);
        ++presents_;
        const Phase phase = phase_.load();
        if (phase == Phase::Idle || phase == Phase::Processing || !cap_) return;
        if (phase == Phase::Baseline || phase == Phase::Steps) {
            if (presents_ - startedAt_ > kAbandonedPresents) {
                lock.unlock();
                fail("no assetEnd from SQF");
                return;
            }
            if (phase == Phase::Baseline) { ++cap_->baselineFrames; return; }
            if (!frameDraws_.empty()) {
                PendingFrame frame;
                frame.present = presents_;
                frame.draws = std::move(frameDraws_);
                frameDraws_.clear();
                pending_.push_back(std::move(frame));
            }
            resolvePendingLocked(false, trash);
            return;
        }

        ID3D11Device* device = hook::armaDevice();
        if (!device) return;
        ComPtr<ID3D11DeviceContext> ctx;
        device->GetImmediateContext(ctx.GetAddressOf());
        if (!ctx) return;
        // D3D11 calls made from inside a listener callback go straight to the original functions
        // (hook/hooks.h), so the copies and maps below are not recorded as Arma's.

        if (phase == Phase::Copying) {
            if (!copyListBuilt_) {
                trash.draws.insert(trash.draws.end(), std::make_move_iterator(frameDraws_.begin()), std::make_move_iterator(frameDraws_.end()));
                frameDraws_.clear();
                // The last frames may still be waiting for their snapshot; one more present is given, then ranges are guessed.
                resolvePendingLocked(presents_ - endedAt_ >= kSnapshotWaitPresents, trash);
                if (!pending_.empty()) return;
                cap_->pieces.reserve(pieces_.size());
                for (auto& kv : pieces_) {
                    for (void* tex : kv.second.tex) {
                        const auto it = cap_->textures.find(tex);
                        if (it != cap_->textures.end()) it->second.wanted = true;
                    }
                    cap_->pieces.push_back(kv.second);
                }
                copyListBuilt_ = true;
            }
            if (issueCopies(device, ctx.Get())) phase_.store(Phase::Reading);
            return;
        }

        // Phase::Reading
        if (!readBack(ctx.Get())) return;
        // Everything is in plain memory now. The capture leaves the listener under the lock; its D3D
        // references are dropped on this thread once the lock is released, then a worker does the rest.
        done.reset(cap_.release());
        resetLocked(trash);
        phase_.store(Phase::Processing);
        lock.unlock();
        for (auto& kv : done->buffers) { kv.second.buffer.Reset(); kv.second.staging.Reset(); }
        for (auto& kv : done->textures) { kv.second.texture.Reset(); kv.second.staging.Reset(); }
        const std::shared_ptr<Capture> cap = done;
        jobs::run([this, cap] {
            std::string json;
            try {
                json = processCapture(*cap);
            } catch (const std::exception& e) {
                RTG_LOGE("trial", "%s: processing failed: %s", cap->model.c_str(), e.what());
                json = "{\"model\":\"" + jsonEscape(cap->model) + "\",\"ok\":false,\"error\":\"processing failed\"}";
            } catch (...) {
                RTG_LOGE("trial", "%s: processing failed", cap->model.c_str());
            }
            {
                std::lock_guard<std::mutex> resultLock(resultMu_);
                lastResult_ = std::move(json);
            }
            phase_.store(Phase::Idle);
        });
    }

    // Issues GPU-side copies into staging resources, a budget's worth per frame. True when all are issued.
    bool issueCopies(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        uint64_t budget = kCopyBudgetBytes;
        bool all = true;
        for (auto& kv : cap_->buffers) {
            BufferCapture& b = kv.second;
            if (b.copied || b.done) continue;
            if (!b.usable) { b.done = true; continue; }
            if (budget == 0) { all = false; continue; }
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = b.desc.ByteWidth;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->CreateBuffer(&desc, nullptr, b.staging.GetAddressOf()))) { b.done = true; continue; }
            ctx->CopyResource(b.staging.Get(), b.buffer.Get());
            b.copied = true;
            b.copiedAt = presents_;
            budget -= std::min<uint64_t>(budget, desc.ByteWidth);
        }
        for (auto& kv : cap_->textures) {
            TextureCapture& t = kv.second;
            if (t.copied || t.done) continue;
            if (!t.usable || !t.wanted) { t.done = true; continue; }
            if (budget == 0) { all = false; continue; }
            D3D11_TEXTURE2D_DESC desc = t.desc;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.MiscFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, t.staging.GetAddressOf()))) { t.done = true; continue; }
            ctx->CopyResource(t.staging.Get(), t.texture.Get());
            t.copied = true;
            t.copiedAt = presents_;
            budget -= std::min<uint64_t>(budget, textureBytes(t.desc));
        }
        return all;
    }

    static uint64_t textureBytes(const D3D11_TEXTURE2D_DESC& desc) {
        const FormatSize fs = formatSize(static_cast<uint32_t>(desc.Format));
        uint64_t total = 0;
        for (uint32_t mip = 0; mip < desc.MipLevels; ++mip) {
            uint32_t rowBytes = 0, rows = 0;
            mipLayout(fs, desc.Width, desc.Height, mip, rowBytes, rows);
            total += static_cast<uint64_t>(rowBytes) * rows;
        }
        return total;
    }

    // Maps finished staging copies without waiting (D3D11_MAP_FLAG_DO_NOT_WAIT) and copies them out,
    // a budget's worth per frame. True when nothing is left to read.
    bool readBack(ID3D11DeviceContext* ctx) {
        uint64_t budget = kReadBudgetBytes;
        bool all = true;
        for (auto& kv : cap_->buffers) {
            BufferCapture& b = kv.second;
            if (b.done) continue;
            if (presents_ - b.copiedAt > kReadbackTimeoutPresents) { b.done = true; continue; }
            if (budget == 0 || presents_ - b.copiedAt < kReadbackDelayPresents) { all = false; continue; }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const HRESULT hr = ctx->Map(b.staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) { all = false; continue; }
            if (SUCCEEDED(hr) && mapped.pData) {
                const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
                b.bytes.assign(src, src + b.desc.ByteWidth);
                ctx->Unmap(b.staging.Get(), 0);
                budget -= std::min<uint64_t>(budget, b.desc.ByteWidth);
            }
            b.done = true;
        }
        for (auto& kv : cap_->textures) {
            TextureCapture& t = kv.second;
            if (t.done) continue;
            if (presents_ - t.copiedAt > kReadbackTimeoutPresents) { t.done = true; continue; }
            if (budget == 0 || presents_ - t.copiedAt < kReadbackDelayPresents) { all = false; continue; }
            const FormatSize fs = formatSize(static_cast<uint32_t>(t.desc.Format));
            std::vector<uint8_t> pixels;
            pixels.reserve(static_cast<size_t>(textureBytes(t.desc)));
            bool stillDrawing = false, failed = false;
            for (uint32_t mip = 0; mip < t.desc.MipLevels && !failed; ++mip) {
                D3D11_MAPPED_SUBRESOURCE mapped{};
                const HRESULT hr = ctx->Map(t.staging.Get(), mip, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
                if (hr == DXGI_ERROR_WAS_STILL_DRAWING) { stillDrawing = true; break; }
                if (FAILED(hr) || !mapped.pData) { failed = true; break; }
                uint32_t rowBytes = 0, rows = 0;
                mipLayout(fs, t.desc.Width, t.desc.Height, mip, rowBytes, rows);
                if (mapped.RowPitch < rowBytes) failed = true;
                const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
                for (uint32_t row = 0; row < rows && !failed; ++row) pixels.insert(pixels.end(), src + static_cast<size_t>(row) * mapped.RowPitch, src + static_cast<size_t>(row) * mapped.RowPitch + rowBytes);
                ctx->Unmap(t.staging.Get(), mip);
            }
            if (stillDrawing) { all = false; continue; }   // the whole texture is retried next frame
            if (!failed) {
                budget -= std::min<uint64_t>(budget, pixels.size());
                t.pixels = std::move(pixels);
            }
            t.done = true;
        }
        return all;
    }

    std::atomic<Phase> phase_{Phase::Idle};
    std::mutex mu_;                       // everything below, except where noted
    std::unique_ptr<Capture> cap_;
    std::mutex baselineMu_;               // only baseline_; taken after mu_ or alone, never held across a Release
    std::unordered_set<void*> baseline_;  // buffers drawn before the model appeared
    std::vector<RawDraw> frameDraws_;     // the model's draws in the frame being recorded
    std::deque<PendingFrame> pending_;    // frames waiting for capture/'s snapshot
    std::map<PieceKey, Piece> pieces_;
    uint32_t step_ = 0;
    bool copyListBuilt_ = false;
    uint64_t presents_ = 0, startedAt_ = 0, endedAt_ = 0, lastTexelChange_ = 0;   // counted in frames presented while a trial runs

    std::mutex createdMu_;
    std::unordered_set<void*> created_;   // resources created since the hooks went in

    std::mutex resultMu_;
    std::string lastResult_;
};

TrialListener& listener() {
    static TrialListener l;
    return l;
}

}  // namespace

void installTrialListener() {
    static std::atomic<bool> installed{false};
    if (!installed.exchange(true)) hook::addListener(&listener());
}

std::string trialNext() {
    if (listener().busy() || !safety::active()) return {};
    const std::vector<std::string> next = assetCache().pendingModels(1);
    return next.empty() ? std::string() : next.front();
}

bool trialBegin(const std::string& modelPath) {
    try {
        return listener().begin(modelPath);
    } catch (...) {
        RTG_LOGE("trial", "assetBegin failed");
        return false;
    }
}

void trialEnd(const std::string& modelPath) {
    try {
        listener().end(modelPath);
    } catch (...) {
        RTG_LOGE("trial", "assetEnd failed");
    }
}

void trialAbort() {
    try {
        listener().abort();
    } catch (...) {
        RTG_LOGE("trial", "abort failed");
    }
}

bool trialBusy() { return listener().busy(); }

std::string trialStatusJson() { return listener().lastResult(); }

}  // namespace rtg::assets
