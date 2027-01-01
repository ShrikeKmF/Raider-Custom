#include "capture/recorder.h"
#include "hook/context_state.h"
#include "cutover/cutover_internal.h"
#include "probe/shader_table.h"
#include "safety/safety.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <bit>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace rtg::capture {

constexpr uint32_t kNone = UINT32_MAX;

// Where draws of one context go. The immediate context's sink is the frame itself; a deferred context
// fills a segment that is merged into the frame when its command list is executed.
struct Sink {
    std::vector<DrawRecord>* draws = nullptr;
    std::vector<PassRecord>* passes = nullptr;
    uint32_t drawCount = 0;          // draws seen (also counts the ones not recorded in Stats mode)
    uint32_t recorded = 0;           // DrawRecords in use at the front of *draws
    bool full = false;               // making DrawRecords
    bool passDirty = true;           // targets may have changed since the last draw
    uint32_t byKind[kPassKinds] = {};
    uint32_t toBackBuffer = 0, fullScreen = 0, depthOnly = 0, unknownShader = 0, skipped = 0;
    // Back-buffer bookkeeping for finding the first interface draw (indices local to this sink).
    uint32_t bbFullScreen = 0;       // full-screen draws and copies into the back buffer
    uint32_t firstBbDraw = kNone;    // first ordinary draw into the back buffer
    uint32_t afterLastFullScreen = kNone;   // first ordinary back-buffer draw after the last full-screen one
    uint32_t firstUiRole = kNone;    // first draw whose shaders the table calls "ui"
    uint32_t cameraDraw = kNone;     // first recorded draw whose VS has camera fields in the table
    // Deferred segments: pass kinds drawn into a main-view-sized target, and the targets of the first such draw.
    uint32_t mainViewKinds = 0;
    uint64_t mainViewColor = 0, mainViewDepth = 0;

    void resetCounts() {
        drawCount = recorded = 0;
        passDirty = true;
        memset(byKind, 0, sizeof(byKind));
        toBackBuffer = fullScreen = depthOnly = unknownShader = skipped = 0;
        bbFullScreen = 0;
        firstBbDraw = afterLastFullScreen = firstUiRole = cameraDraw = kNone;
        mainViewKinds = 0;
        mainViewColor = mainViewDepth = 0;
    }
};

struct Segment {
    std::vector<DrawRecord> draws;
    std::vector<PassRecord> passes;
    std::vector<std::pair<hook::ResourceRecord*, std::shared_ptr<const std::vector<uint8_t>>>> uploads;
    Sink sink;
    uint64_t finishedFrame = 0;
    Segment() {
        sink.draws = &draws;
        sink.passes = &passes;
    }
};

struct ContextCapture {
    std::unique_ptr<Segment> segment;
};

namespace {

void deleteCapture(ContextCapture* c) { delete c; }

std::atomic<Mode> g_mode{Mode::Off};
std::atomic<uint32_t> g_fullEvery{0};
std::atomic<bool> g_immediateFull{false};   // the frame being written gets DrawRecords
std::atomic<bool> g_deferredFull{false};    // deferred contexts make DrawRecords (this frame or the next is full)
std::atomic<bool> g_counting{false};        // Stats or Full: the frame being written is counted
std::atomic<bool> g_cbFromTable{false};     // Full mode: copy only the constant buffers the shader table names
std::atomic<bool> g_uiRolesKnown{false};
std::atomic<BeforeUiFn> g_beforeUi{nullptr};
std::atomic<PublishedFn> g_published{nullptr};
std::atomic<BeforePassFn> g_beforePass{nullptr};
std::atomic<uint32_t> g_beforePassMask{0};
std::atomic<FrameBeginFn> g_frameBegin{nullptr};
std::atomic<uint32_t> g_backWidth{0}, g_backHeight{0};   // back buffer size of the frame being recorded
std::atomic<uint64_t> g_frameNumber{1};

// Everything below is touched only by the thread driving the immediate context (draws, Execute, Present).
struct FrameState {
    FrameSnapshot* snapshot = nullptr;
    Sink sink;
    ID3D11DeviceContext* immediate = nullptr;
    uint32_t drawsDeferred = 0, commandLists = 0, unrecorded = 0;
    uint32_t instancedDraws = 0, instancedWithData = 0;   // recorded draws with a per-instance stream, and those whose bytes were had
    bool composed = false;
    bool passCallDone = false;       // the before-pass callback did its work this frame
    uint64_t passCallTried = 0;      // pass and role of the last attempt that was turned down
    bool timed = false;              // a probe sample: full records and call timing
    bool callTimed = false;          // call timing is on for this frame
    uint64_t hookTimedFrame = 0;     // newest timed frame and its results
    double hookMsMain = 0, hookMsOthers = 0;
    // Learned from earlier frames: how many full-screen draws reach the back buffer before the interface.
    uint32_t expectedFullScreen = 0;
    uint32_t stableFrames = 0;
    int64_t lastPresentTicks = 0;
    uint64_t lastPresentTsc = 0;     // the processor's counter at the same moment: the hooks time calls with it
};
FrameState g_frame;
double g_msPerTick = 0;
std::atomic<int64_t> g_extensionTicks{0};
std::atomic<uint32_t> g_extensionCalls{0};
static_assert(kCallGroups == hook::kCallGroups, "FrameStats and the hooks must agree on the call groups");
double g_msPerTsc = 0;               // measured over the frame being finished; Present thread only

std::mutex g_scriptLock;
ScriptFrameState g_script;

std::mutex g_statsLock;
FrameStats g_lastStats;

// Command lists finished but not yet executed, and segments waiting to be reused.
std::mutex g_listLock;
std::unordered_map<void*, std::unique_ptr<Segment>> g_pendingLists;
std::vector<std::unique_ptr<Segment>> g_freeSegments;

std::unique_ptr<Segment> takeSegment() {
    {
        std::lock_guard<std::mutex> guard(g_listLock);
        if (!g_freeSegments.empty()) {
            std::unique_ptr<Segment> s = std::move(g_freeSegments.back());
            g_freeSegments.pop_back();
            return s;
        }
    }
    return std::make_unique<Segment>();
}

void recycleSegmentLocked(std::unique_ptr<Segment> s) {
    s->passes.clear();
    s->uploads.clear();
    s->sink.resetCounts();   // s->draws keeps its records: they are overwritten in place next time
    if (g_freeSegments.size() < 256) g_freeSegments.push_back(std::move(s));
}

inline bool sameTargets(const PassRecord& p, const hook::BoundState& b) {
    return p.depthTarget == b.depthTarget && memcmp(p.colorTargets, b.colorTargets, sizeof(p.colorTargets)) == 0;
}

inline void openPassIfNeeded(Sink& sink, const hook::BoundState& b) {
    if (!sink.passDirty) return;
    sink.passDirty = false;
    // Arma may set the same targets again between draws; that is not a new pass.
    if (!sink.passes->empty() && sameTargets(sink.passes->back(), b)) return;
    PassRecord& p = sink.passes->emplace_back();
    memcpy(p.colorTargets, b.colorTargets, sizeof(p.colorTargets));
    p.depthTarget = b.depthTarget;
    p.width = b.targetWidth;
    p.height = b.targetHeight;
    p.firstDraw = sink.drawCount;
}

// A draw that covers its whole target with a handful of vertices: a post-process or blit step.
inline bool isFullScreen(const hook::BoundState& b) {
    const hook::DrawCall& d = b.draw;
    const uint32_t count = d.indexed ? d.indexCount : d.vertexCount;
    if (d.indirect || d.autoCount || d.instanceCount != 1 || count < 3 || count > 6) return false;
    return b.targetWidth > 0 && b.viewport[2] >= static_cast<float>(b.targetWidth) && b.viewport[3] >= static_cast<float>(b.targetHeight);
}

// Roles the renderer draws itself from recorded draws (render/moving.cpp): only these need per-instance data.
constexpr uint32_t kInstanceRoles = (1u << static_cast<uint32_t>(PassKind::Opaque)) | (1u << static_cast<uint32_t>(PassKind::Terrain)) |
                                    (1u << static_cast<uint32_t>(PassKind::Vegetation)) | (1u << static_cast<uint32_t>(PassKind::Transparent)) |
                                    (1u << static_cast<uint32_t>(PassKind::Particles));

inline void fillRecord(DrawRecord& r, hook::ContextState& s, const Sink& sink, bool fullScreen, uint8_t role) {
    const hook::BoundState& b = s.bound;
    r = b.proto;   // copy-assign: the record's cbs vector keeps its capacity from the last frame
    const hook::DrawCall& d = b.draw;
    r.index = sink.drawCount;
    r.passIndex = static_cast<uint32_t>(sink.passes->size() - 1);
    r.vertexCount = d.vertexCount;
    r.indexCount = d.indexCount;
    r.instanceCount = d.instanceCount;
    r.startIndex = d.startIndex;
    r.startVertex = d.startVertex;
    r.baseVertex = static_cast<uint32_t>(d.baseVertex);
    r.startInstance = d.startInstance;
    r.indirect = d.indirect;
    if (!d.indexed) r.ib = BufferRange();
    r.screenCoverage = fullScreen ? 1.0f : 0.0f;   // only known for certain here; the probe measures the rest
    // Per-instance data, for vertex shaders the table says take some from a vertex buffer.
    const hook::ShaderRecord* vs = b.shader[0];
    if (const uint32_t slot = vs ? vs->instanceSlot.load(std::memory_order_relaxed) : 0u; slot && !s.deferred && !d.indirect && ((kInstanceRoles >> role) & 1u)) {
        const BufferRange& stream = r.vb[slot];
        r.instanceSlot = static_cast<uint8_t>(slot);
        r.instanceStride = stream.stride;
        ++g_frame.instancedDraws;
        hook::ResourceRecord* rec = hook::liveResource(reinterpret_cast<const void*>(stream.resourceId));
        if (rec && rec->kind == 0 && stream.stride) {
            // First use: its contents are kept from the next upload on. After that: a copy of this draw's range.
            if (!rec->instanceStream.load(std::memory_order_relaxed)) {
                if (hook::detail::instanceBudgetLeft() >= static_cast<int64_t>(rec->width)) rec->keepAsInstanceStream();
            } else r.instanceData = rec->copyRange(static_cast<uint64_t>(stream.offset) + static_cast<uint64_t>(d.startInstance) * stream.stride,
                                                 static_cast<uint64_t>(d.instanceCount) * stream.stride);
            if (r.instanceData) ++g_frame.instancedWithData;
        }
    }
    // Constant buffers, each as a shared snapshot of its contents now. For the renderer: only the ones the
    // shader table names a field in for the bound shaders (none while the table is empty). For a probe
    // sample: every slot the shaders declare, because the probe is what works out which ones matter.
    const bool fromTable = g_cbFromTable.load(std::memory_order_relaxed);
    uint64_t named = 0;
    if (fromTable)
        for (const hook::ShaderRecord* shader : b.shader)
            if (shader) named |= shader->tableCb.load(std::memory_order_relaxed);
    for (uint32_t stage = 0; stage < 3; ++stage) {
        const hook::ShaderRecord* shader = b.shader[stage];
        if (!shader && !fromTable) continue;
        uint32_t mask = fromTable ? static_cast<uint32_t>(named >> (16 * stage)) & 0x3FFFu : shader->cbMask.load(std::memory_order_relaxed);
        for (; mask; mask &= mask - 1) {
            const uint32_t slot = static_cast<uint32_t>(std::countr_zero(mask));
            hook::ResourceRecord* rec = b.cb[stage][slot];
            if (!rec) continue;
            auto data = hook::detail::constantBufferNow(s, rec);
            if (data) r.cbs.push_back(CbSnapshot{slot, stage, std::move(data)});
        }
    }
}

void composeNow(ID3D11DeviceContext* immediate) {
    g_frame.composed = true;
    if (BeforeUiFn fn = g_beforeUi.load(std::memory_order_acquire)) fn(immediate, g_frameNumber.load(std::memory_order_relaxed));
}

inline bool isMainView(const hook::BoundState& b) {
    return b.colorTargets[0] && isMainViewSize(b.targetWidth, b.targetHeight);
}

// 'attempt' names the pass and role: a refused attempt is not repeated for every draw of that pass.
void beforePassNow(ID3D11DeviceContext* immediate, uint8_t role, uint64_t attempt) {
    if (g_frame.passCallTried == attempt) return;
    g_frame.passCallTried = attempt;
    BeforePassFn fn = g_beforePass.load(std::memory_order_acquire);
    if (fn && fn(immediate, g_frameNumber.load(std::memory_order_relaxed), static_cast<PassKind>(role))) g_frame.passCallDone = true;
}

// The structural guess is trusted once the count of full-screen back-buffer draws has repeated.
inline bool structureKnown() { return g_frame.expectedFullScreen > 0 && g_frame.stableFrames >= 2; }

class Recorder final : public hook::Listener {
public:
    uint32_t interests() const override {
        return hook::InterestPresent | hook::InterestDraw | hook::InterestTargets | hook::InterestCommandLists | hook::InterestCopy;
    }

    bool onDraw(ID3D11DeviceContext* ctx, uint32_t) override {
        if (!g_counting.load(std::memory_order_relaxed)) return true;
        hook::ContextState* s = hook::detail::currentContext();
        if (!s) return true;
        Sink* sink;
        if (s->deferred) {
            if (!s->capture) s->capture = {new ContextCapture(), deleteCapture};
            ContextCapture& cap = *s->capture;
            if (!cap.segment) cap.segment = takeSegment();
            sink = &cap.segment->sink;
            if (sink->drawCount == 0) sink->full = g_deferredFull.load(std::memory_order_relaxed);   // fixed for the whole list
        } else {
            sink = &g_frame.sink;
            if (!sink->draws) return true;   // no frame open yet (before the first Present)
            g_frame.immediate = ctx;
        }
        const hook::BoundState& b = s->bound;
        openPassIfNeeded(*sink, b);
        PassRecord& pass = sink->passes->back();

        const hook::ShaderRecord* vs = b.shader[0];
        const hook::ShaderRecord* ps = b.shader[1];
        // As ShaderTable::roleOf: the vertex shader's role, unless it is shared and the pixel shader has one.
        uint8_t role = vs ? vs->role.load(std::memory_order_relaxed) : uint8_t{0};
        if (ps && (!role || vs->shared.load(std::memory_order_relaxed))) {
            const uint8_t fromPixel = ps->role.load(std::memory_order_relaxed);
            if (fromPixel) role = fromPixel;
        }
        if (role >= kPassKinds) role = 0;
        ++sink->byKind[role];
        if (pass.kind == PassKind::Unknown && role) pass.kind = static_cast<PassKind>(role);
        if ((b.shaderObject[0] && !vs) || (b.shaderObject[1] && !ps)) ++sink->unknownShader;
        if (!b.colorTargets[0] && b.depthTarget) ++sink->depthOnly;

        if (((g_beforePassMask.load(std::memory_order_relaxed) >> role) & 1u) && isMainView(b)) {
            if (s->deferred) {
                if (!sink->mainViewKinds) {
                    sink->mainViewColor = b.colorTargets[0];
                    sink->mainViewDepth = b.depthTarget;
                }
                sink->mainViewKinds |= 1u << role;
            } else if (!g_frame.passCallDone) {
                beforePassNow(ctx, role, (static_cast<uint64_t>(sink->passes->size()) << 8) | role);
            }
        }

        const bool fullScreen = isFullScreen(b);
        if (fullScreen) ++sink->fullScreen;
        if (b.targetIsBackBuffer) {
            ++sink->toBackBuffer;
            const bool uiRole = role == static_cast<uint8_t>(PassKind::Ui);
            if (!s->deferred && !g_frame.composed) {
                // Live decision, before this draw runs: is it the first interface draw?
                const bool byRole = g_uiRolesKnown.load(std::memory_order_relaxed);
                if (byRole ? uiRole : (!fullScreen && structureKnown() && sink->bbFullScreen >= g_frame.expectedFullScreen))
                    composeNow(ctx);
            }
            if (fullScreen) {
                ++sink->bbFullScreen;
                sink->afterLastFullScreen = kNone;
            } else {
                if (sink->firstBbDraw == kNone) sink->firstBbDraw = sink->drawCount;
                if (sink->afterLastFullScreen == kNone) sink->afterLastFullScreen = sink->drawCount;
            }
            if (uiRole && sink->firstUiRole == kNone) sink->firstUiRole = sink->drawCount;
        }

        bool keep = true;
        if (sink->full) {
            DrawRecord& r = sink->recorded < sink->draws->size() ? (*sink->draws)[sink->recorded] : sink->draws->emplace_back();
            fillRecord(r, *s, *sink, fullScreen, role);
            if (vs && sink->cameraDraw == kNone && vs->cameraFields.load(std::memory_order_relaxed)) sink->cameraDraw = sink->recorded;
            ++sink->recorded;
            if (cutover::detail::enabled() && cutover::detail::skipDraw(*s, r, static_cast<PassKind>(role))) {
                keep = false;
                ++sink->skipped;
            }
        }
        ++pass.drawCount;
        ++sink->drawCount;
        return keep;
    }

    void onTargetsChanged(ID3D11DeviceContext*) override {
        hook::ContextState* s = hook::detail::currentContext();
        if (!s) return;
        if (!s->deferred) g_frame.sink.passDirty = true;
        else if (s->capture && s->capture->segment) s->capture->segment->sink.passDirty = true;
    }

    void onCopy(ID3D11DeviceContext*, void* dst, void*) override {
        // A copy or resolve into the back buffer is the blit of the finished 3D image: same meaning as a full-screen draw.
        hook::ContextState* s = hook::detail::currentContext();
        if (!s || s->deferred || !g_counting.load(std::memory_order_relaxed)) return;
        const hook::ResourceRecord* rec = hook::liveResource(dst);
        if (rec && rec->backBuffer) {
            ++g_frame.sink.bbFullScreen;
            g_frame.sink.afterLastFullScreen = kNone;
        }
    }

    void onFinishCommandList(ID3D11DeviceContext*, void* list) override {
        hook::ContextState* s = hook::detail::currentContext();
        if (!s || !s->capture || !s->capture->segment) {
            if (s && !s->cbUploads.empty()) {
                // No draws, but uploads still take effect when the list runs.
                std::unique_ptr<Segment> seg = takeSegment();
                seg->uploads.swap(s->cbUploads);
                seg->finishedFrame = g_frameNumber.load(std::memory_order_relaxed);
                std::lock_guard<std::mutex> guard(g_listLock);
                g_pendingLists[list] = std::move(seg);
            }
            return;
        }
        std::unique_ptr<Segment> seg = std::move(s->capture->segment);
        seg->uploads.swap(s->cbUploads);
        seg->finishedFrame = g_frameNumber.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> guard(g_listLock);
        std::unique_ptr<Segment>& slot = g_pendingLists[list];
        if (slot) recycleSegmentLocked(std::move(slot));   // an old list died at this address without being executed
        slot = std::move(seg);
    }

    void onExecuteCommandList(ID3D11DeviceContext* ctx, void* list) override {
        std::unique_ptr<Segment> seg;
        {
            std::lock_guard<std::mutex> guard(g_listLock);
            auto it = g_pendingLists.find(list);
            if (it == g_pendingLists.end()) return;   // recorded before recording was on, or executed a second time
            seg = std::move(it->second);
            g_pendingLists.erase(it);
        }
        // Uploads recorded in the list are the buffers' contents from here on.
        for (auto& upload : seg->uploads) upload.first->adopt(upload.second);

        Sink& frame = g_frame.sink;
        Sink& part = seg->sink;
        if (frame.draws && frame.full && !part.full) {
            // Recorded before full recording was on (a mode switch): counted, but kept out of the snapshot
            // so that draws[i].index == i and the pass ranges stay true.
            g_frame.unrecorded += part.drawCount;
        } else if (frame.draws && g_counting.load(std::memory_order_relaxed) && part.drawCount) {
            g_frame.immediate = ctx;
            const uint32_t base = frame.drawCount;
            if (!g_frame.passCallDone && (part.mainViewKinds & g_beforePassMask.load(std::memory_order_relaxed))) {
                // The callee works on the targets bound on the immediate context; a list binds its own, so this
                // only fits when the immediate context already has the same ones.
                const hook::ContextState* imm = hook::detail::currentContext();
                if (imm && !imm->deferred && imm->bound.colorTargets[0] == part.mainViewColor && imm->bound.depthTarget == part.mainViewDepth) {
                    const uint8_t first = static_cast<uint8_t>(std::countr_zero(part.mainViewKinds & g_beforePassMask.load(std::memory_order_relaxed)));
                    beforePassNow(ctx, first, (static_cast<uint64_t>(frame.passes->size()) << 8) | first | (1ull << 63));
                }
            }
            if (!g_frame.composed) {
                // The list runs as one piece, so the image goes in before the whole list if the interface starts inside it.
                const bool byRole = g_uiRolesKnown.load(std::memory_order_relaxed);
                if (byRole ? part.firstUiRole != kNone
                           : (structureKnown() && frame.bbFullScreen >= g_frame.expectedFullScreen && part.firstBbDraw != kNone))
                    composeNow(ctx);
            }
            if (part.bbFullScreen) {
                frame.bbFullScreen += part.bbFullScreen;
                frame.afterLastFullScreen = part.afterLastFullScreen == kNone ? kNone : base + part.afterLastFullScreen;
            } else if (frame.afterLastFullScreen == kNone && part.firstBbDraw != kNone) {
                frame.afterLastFullScreen = base + part.firstBbDraw;
            }
            if (frame.firstBbDraw == kNone && part.firstBbDraw != kNone) frame.firstBbDraw = base + part.firstBbDraw;
            if (frame.firstUiRole == kNone && part.firstUiRole != kNone) frame.firstUiRole = base + part.firstUiRole;

            const uint32_t passBase = static_cast<uint32_t>(frame.passes->size());
            for (PassRecord p : seg->passes) {
                p.firstDraw += base;
                frame.passes->push_back(p);
            }
            if (frame.full && part.full) {
                const uint32_t recordBase = frame.recorded;
                for (uint32_t i = 0; i < part.recorded; ++i) {
                    if (frame.recorded >= frame.draws->size()) frame.draws->emplace_back();
                    DrawRecord& dst = (*frame.draws)[frame.recorded++];
                    std::swap(dst, seg->draws[i]);   // swap, not move: both sides keep their vectors' capacity
                    dst.index += base;
                    dst.passIndex += passBase;
                }
                if (frame.cameraDraw == kNone && part.cameraDraw != kNone) frame.cameraDraw = recordBase + part.cameraDraw;
            }
            for (int k = 0; k < kPassKinds; ++k) frame.byKind[k] += part.byKind[k];
            frame.toBackBuffer += part.toBackBuffer;
            frame.fullScreen += part.fullScreen;
            frame.depthOnly += part.depthOnly;
            frame.unknownShader += part.unknownShader;
            frame.skipped += part.skipped;
            frame.drawCount += part.drawCount;
            frame.passDirty = true;
            g_frame.drawsDeferred += part.drawCount;
        }
        ++g_frame.commandLists;
        std::lock_guard<std::mutex> guard(g_listLock);
        recycleSegmentLocked(std::move(seg));
    }

    void onPresentBegin(IDXGISwapChain*) override {
        if (g_frame.snapshot) finishFrame();
        beginFrame();
    }

    void onResize(IDXGISwapChain*, uint32_t, uint32_t) override {
        // The structure learned for the old back buffer may not hold; learn it again.
        g_frame.stableFrames = 0;
    }

private:
    static void harvest(hook::ContextState& s, void* user) {
        FrameStats& st = *static_cast<FrameStats*>(user);
        hook::ContextCounters& c = s.counters;
        const int64_t total = c.ticksTotal.exchange(0, std::memory_order_relaxed);
        const int64_t original = c.ticksOriginal.exchange(0, std::memory_order_relaxed);
        const uint32_t calls = c.calls.exchange(0, std::memory_order_relaxed);
        c.draws.store(0, std::memory_order_relaxed);
        st.dispatches += c.dispatches.exchange(0, std::memory_order_relaxed);
        st.clears += c.clears.exchange(0, std::memory_order_relaxed);
        st.bufferWrites += c.writes.exchange(0, std::memory_order_relaxed);
        st.cbBytesCopied += c.cbBytes.exchange(0, std::memory_order_relaxed);
        for (int g = 0; g < kCallGroups; ++g) {
            st.callsByGroup[g] += c.groupCalls[g].exchange(0, std::memory_order_relaxed);
            st.hookMsByGroup[g] += static_cast<double>(c.groupTicks[g].exchange(0, std::memory_order_relaxed)) * g_msPerTsc;
        }
        if (s.deferred) {
            st.d3dMsDeferred += static_cast<double>(total) * g_msPerTsc;
            st.hookMsDeferred += static_cast<double>(total - original) * g_msPerTsc;
            st.callsDeferred += calls;
            if (calls) ++st.deferredContexts;
        } else {
            st.d3dMsImmediate += static_cast<double>(total) * g_msPerTsc;
            st.hookMsImmediate += static_cast<double>(total - original) * g_msPerTsc;
            st.callsImmediate += calls;
        }
    }

    void finishFrame() {
        FrameSnapshot& f = *g_frame.snapshot;
        Sink& sink = g_frame.sink;
        const bool byRole = g_uiRolesKnown.load(std::memory_order_relaxed);
        // Looking back over the whole frame: where the interface started.
        uint32_t uiFirst = byRole ? sink.firstUiRole : (sink.bbFullScreen ? sink.afterLastFullScreen : kNone);
        if (!g_frame.composed && g_frame.immediate && (byRole || (structureKnown() && sink.bbFullScreen >= g_frame.expectedFullScreen)))
            composeNow(g_frame.immediate);   // a frame with no interface at all: the image still has to go in

        FrameStats st;
        st.frameNumber = f.frameNumber;
        st.full = sink.full;
        st.timed = g_frame.callTimed;
        st.draws = sink.drawCount;
        st.drawsDeferred = g_frame.drawsDeferred;
        st.commandLists = g_frame.commandLists;
        st.unrecordedDraws = g_frame.unrecorded;
        st.passes = static_cast<uint32_t>(f.passes.size());
        memcpy(st.drawsByKind, sink.byKind, sizeof(st.drawsByKind));
        st.drawsToBackBuffer = sink.toBackBuffer;
        st.fullScreenDraws = sink.fullScreen;
        st.depthOnlyDraws = sink.depthOnly;
        st.drawsUnknownShader = sink.unknownShader;
        st.skippedDraws = sink.skipped;
        st.instancedDraws = g_frame.instancedDraws;
        st.instancedDrawsWithData = g_frame.instancedWithData;
        st.uiFirstDraw = uiFirst;
        st.composed = g_frame.composed;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (g_frame.lastPresentTicks) st.frameMs = static_cast<double>(now.QuadPart - g_frame.lastPresentTicks) * g_msPerTick;
        g_frame.lastPresentTicks = now.QuadPart;
        // How long one tick of the processor's counter was during this frame, from the two clocks' spans.
        const uint64_t tsc = __rdtsc();
        g_msPerTsc = (st.frameMs > 0 && tsc > g_frame.lastPresentTsc) ? st.frameMs / static_cast<double>(tsc - g_frame.lastPresentTsc) : 0.0;
        g_frame.lastPresentTsc = tsc;

        hook::detail::forEachContext(&harvest, &st);
        if (g_msPerTsc <= 0) st.timed = false;   // first frame: the counter is not calibrated yet
        st.presentMs = static_cast<double>(hook::detail::lastPresentTicks()) * g_msPerTsc;
        st.extensionCalls = g_extensionCalls.exchange(0, std::memory_order_relaxed);
        st.extensionMs = static_cast<double>(g_extensionTicks.exchange(0, std::memory_order_relaxed)) * g_msPerTsc;
        if (st.timed)
            st.timingMs = static_cast<double>(hook::detail::timingSelfTicks()) * g_msPerTsc * static_cast<double>(st.callsImmediate + st.callsDeferred);
        if (st.timed) {
            g_frame.hookTimedFrame = st.frameNumber;
            g_frame.hookMsMain = st.hookMsImmediate;
            g_frame.hookMsOthers = st.hookMsDeferred;
        }
        st.hookTimedFrame = g_frame.hookTimedFrame;
        st.hookMsMainThread = g_frame.hookMsMain;
        st.hookMsOtherThreads = g_frame.hookMsOthers;
        f.draws.resize(sink.full ? sink.recorded : 0);
        f.cpuMsInD3D = st.timed ? st.d3dMsImmediate + st.d3dMsDeferred : 0;
        f.uiFirstDraw = uiFirst;   // field is 64-bit; UINT32_MAX still means "none"
        {
            std::lock_guard<std::mutex> guard(g_scriptLock);
            f.script = g_script;
        }
        if (sink.cameraDraw != kNone && sink.cameraDraw < f.draws.size()) readCamera(f, f.draws[sink.cameraDraw]);

        g_frame.stableFrames = sink.bbFullScreen == g_frame.expectedFullScreen ? g_frame.stableFrames + 1 : 0;
        g_frame.expectedFullScreen = sink.bbFullScreen;
        {
            std::lock_guard<std::mutex> guard(g_statsLock);
            g_lastStats = st;
        }
        const uint64_t number = f.frameNumber;
        g_frame.snapshot = nullptr;
        sink.draws = nullptr;
        sink.passes = nullptr;
        frameExchange().endWrite();
        if (PublishedFn fn = g_published.load(std::memory_order_acquire)) fn(number);

        // Lists finished long ago and never executed: their command list is gone.
        std::lock_guard<std::mutex> guard(g_listLock);
        for (auto it = g_pendingLists.begin(); it != g_pendingLists.end();) {
            if (it->second->finishedFrame + 8 < number) {
                recycleSegmentLocked(std::move(it->second));
                it = g_pendingLists.erase(it);
            } else {
                ++it;
            }
        }
    }

    // Copies the camera matrices out of the draw's constant buffers, at the places the table names.
    // The values are Arma's own, in Arma's conventions; the table's notes say which, render/ converts.
    static void readCamera(FrameSnapshot& f, const DrawRecord& d) {
        const ShaderInfo* info = shaderTable().find(d.shaders.vs);
        if (!info) return;
        auto read = [&](const char* name, float4x4& out) {
            const CbField* field = info->field(name);
            if (!field) return false;
            for (const CbSnapshot& cb : d.cbs) {
                if (cb.stage != static_cast<uint32_t>(field->stage) || cb.slot != field->slot || !cb.data) continue;
                // "float3x4": three rows are there; what follows them in the buffer is not part of the matrix.
                const size_t bytes = field->kind == "float3x4" ? 48 : 64;
                if (static_cast<size_t>(field->offset) + bytes > cb.data->size()) return false;
                out = float4x4();   // the 4th row stays 0 0 0 1 for a 3-row matrix
                memcpy(out.m.data(), cb.data->data() + field->offset, bytes);
                return true;
            }
            return false;
        };
        const bool view = read("view", f.camera.view);
        const bool proj = read("proj", f.camera.proj);
        bool combined = false;
        if (!view || !proj) {
            // Only a combined matrix is named: it goes in 'view' with 'proj' left as identity.
            f.camera.proj = float4x4();
            combined = read("viewProj", f.camera.view);
        }
        f.camera.valid = (view && proj) || combined;
        f.camera.origin = f.script.cameraPos;
    }

    void beginFrame() {
        const Mode m = g_mode.load(std::memory_order_relaxed);
        const uint64_t number = g_frameNumber.fetch_add(1, std::memory_order_relaxed) + 1;
        const uint32_t every = g_fullEvery.load(std::memory_order_relaxed);
        const bool sampled = m == Mode::Stats && every && number % every == 0;
        const bool sampledNext = m == Mode::Stats && every && (number + 1) % every == 0;
        const bool full = m == Mode::Full || sampled;
        g_counting.store(m != Mode::Off, std::memory_order_relaxed);
        g_immediateFull.store(full, std::memory_order_relaxed);
        // Lists executed in a full frame may be recorded during the frame before it.
        g_deferredFull.store(full || sampledNext, std::memory_order_relaxed);
        hook::detail::setRecording(m != Mode::Off);
        g_cbFromTable.store(m == Mode::Full, std::memory_order_relaxed);
        g_frame.callTimed = sampled || (m == Mode::Full && number % kTimingEvery == 0) || (m == Mode::Stats && number % kPlainTimingEvery == 1);
        // Contents are wanted for every recorded draw; lists run in a full frame may be recorded the frame before.
        hook::detail::setKeepConstantBuffers(full || sampledNext);
        hook::detail::setCallTiming(g_frame.callTimed);
        g_frame.timed = sampled;
        g_frame.composed = false;
        g_frame.passCallDone = false;
        g_frame.passCallTried = 0;
        g_frame.drawsDeferred = g_frame.commandLists = g_frame.unrecorded = 0;
        g_frame.instancedDraws = g_frame.instancedWithData = 0;
        g_frame.sink.resetCounts();
        if (FrameBeginFn fn = g_frameBegin.load(std::memory_order_acquire)) fn(number);
        if (m == Mode::Off) return;

        FrameSnapshot& f = frameExchange().beginWrite();
        f.frameNumber = number;
        g_frame.snapshot = &f;
        g_frame.sink.draws = &f.draws;
        g_frame.sink.passes = &f.passes;
        g_frame.sink.full = full;
        if (const hook::ResourceRecord* back = backBuffer()) {
            f.backbufferWidth = back->width;
            f.backbufferHeight = back->height;
            g_backWidth.store(back->width, std::memory_order_relaxed);
            g_backHeight.store(back->height, std::memory_order_relaxed);
        }
    }

    static const hook::ResourceRecord* backBuffer();
};

Recorder g_recorder;
std::atomic<const hook::ResourceRecord*> g_backBuffer{nullptr};
bool g_added = false;
std::mutex g_installLock;

const hook::ResourceRecord* Recorder::backBuffer() {
    const hook::ResourceRecord* known = g_backBuffer.load(std::memory_order_relaxed);
    if (known && known->backBuffer && known->alive.load(std::memory_order_relaxed)) return known;
    // Rare (first frame, after a resize): find the record flagged by the Present hook.
    const hook::ResourceRecord* found = nullptr;
    hook::registry().resources.forEach([&](const void*, hook::ResourceRecord& r) {
        if (r.backBuffer && r.alive.load(std::memory_order_relaxed)) found = &r;
    });
    g_backBuffer.store(found, std::memory_order_relaxed);
    return found;
}

}  // namespace

void setMode(Mode m) { g_mode.store(m, std::memory_order_relaxed); }
Mode mode() { return g_mode.load(std::memory_order_relaxed); }
const char* callGroupName(int group) {
    static const char* const kNames[kCallGroups] = {"other", "upload", "draw", "set_constants", "set_resources", "set_shader", "set_state"};
    return group >= 0 && group < kCallGroups ? kNames[group] : "other";
}

void noteExtensionCall(int64_t ticks) {
    if (ticks > 0) g_extensionTicks.fetch_add(ticks, std::memory_order_relaxed);
    g_extensionCalls.fetch_add(1, std::memory_order_relaxed);
}

void setFullEvery(uint32_t n) { g_fullEvery.store(n, std::memory_order_relaxed); }

void install() {
    std::lock_guard<std::mutex> guard(g_installLock);
    if (g_added) return;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    g_msPerTick = 1000.0 / static_cast<double>(freq.QuadPart);
    hook::addListener(&g_recorder);
    g_added = true;
}

void remove() {
    std::lock_guard<std::mutex> guard(g_installLock);
    if (!g_added) return;
    hook::removeListener(&g_recorder);
    g_added = false;
    hook::detail::setCallTiming(false);
    hook::detail::setKeepConstantBuffers(true);   // the default until a frame says otherwise
    // The frame that was open is dropped: the exchange hands the same snapshot out again at the next start.
    g_frame = FrameState();
    g_counting.store(false, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lists(g_listLock);
    for (auto& pending : g_pendingLists) recycleSegmentLocked(std::move(pending.second));
    g_pendingLists.clear();
}

void setScriptState(const ScriptFrameState& s) {
    std::lock_guard<std::mutex> guard(g_scriptLock);
    g_script = s;
}

void setUiRolesKnown(bool known) { g_uiRolesKnown.store(known, std::memory_order_relaxed); }
void setBeforeUiCallback(BeforeUiFn fn) { g_beforeUi.store(fn, std::memory_order_release); }
void setPublishedCallback(PublishedFn fn) { g_published.store(fn, std::memory_order_release); }
void setFrameBeginCallback(FrameBeginFn fn) { g_frameBegin.store(fn, std::memory_order_release); }
void setBeforePassCallback(BeforePassFn fn, uint32_t kindMask) {
    g_beforePass.store(fn, std::memory_order_release);
    g_beforePassMask.store(fn ? (kindMask & ~1u) : 0u, std::memory_order_release);   // bit 0 is Unknown: never a trigger
}

FrameStats lastStats() {
    std::lock_guard<std::mutex> guard(g_statsLock);
    return g_lastStats;
}

uint64_t currentFrame() { return g_frameNumber.load(std::memory_order_relaxed); }
bool currentFrameSampled() { return g_frame.timed; }
uint32_t currentDrawOrdinal() { return g_frame.sink.drawCount; }

bool isMainViewSize(uint32_t width, uint32_t height) {
    return width && width == g_backWidth.load(std::memory_order_relaxed) && height == g_backHeight.load(std::memory_order_relaxed);
}

bool isMainViewTarget(void* colorResource) {
    const hook::ResourceRecord* rec = hook::liveResource(colorResource);
    return rec && rec->kind == 1 && isMainViewSize(rec->width, rec->height);
}

}  // namespace rtg::capture
