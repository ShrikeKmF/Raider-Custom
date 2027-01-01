#include "probe/probe.h"
#include "probe/analysis.h"
#include "probe/shader_registry.h"
#include "probe/shader_table.h"
#include "probe/shader_table_json.h"
#include "capture/recorder.h"
#include "hook/bound_state.h"
#include "core/jobs.h"
#include "core/log.h"
#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace rtg::probe {
namespace {

constexpr uint32_t kMaxStamps = 256;        // timestamp queries per sampled frame
constexpr uint32_t kMaxMeasured = 4096;     // draws wrapped in an occlusion query per sampled frame
constexpr uint32_t kGiveUpFrames = 32;      // results not back after this many frames are dropped
constexpr double kWriteEverySeconds = 10.0;

struct Readback {
    int kind = 0;                 // 0 GetData, 1 Map for reading
    std::string what;             // query type, or texture size and format
    uint64_t count = 0, firstFrame = 0, lastFrame = 0;
};

struct Totals {
    uint64_t frames = 0, sampledFrames = 0, timedFrames = 0;
    uint64_t draws = 0, drawsDeferred = 0, unknownShaderDraws = 0, commandLists = 0;
    double frameMs = 0, hookMsImmediate = 0, hookMsDeferred = 0, d3dMsImmediate = 0, d3dMsDeferred = 0;
    uint64_t callsImmediate = 0, callsDeferred = 0;
    double timingMs = 0, hookMsByGroup[capture::kCallGroups] = {};
    uint64_t callsByGroup[capture::kCallGroups] = {};
    uint64_t measuredDraws = 0, sampledDraws = 0;   // coverage: how many draws of sampled frames could be measured
    double gpuMs = 0;
    uint64_t gpuFrames = 0;
    uint32_t maxDeferredContexts = 0;
    uint64_t uiFound = 0;
};

struct State {
    std::mutex lock;                      // rows, readbacks, totals
    std::wstring folder, framesPath, passesPath;
    std::string gameVersion;
    std::string frameRows, passRows;      // waiting to be appended to the files
    std::unordered_map<void*, Readback> readbacks;
    Totals totals;
    LARGE_INTEGER started{};
    double secondsPerTick = 0;
    double lastWrite = 0;
    std::atomic<bool> writing{false};
    std::atomic<bool> analysing{false};
    std::atomic<bool> running{false};
};
State& state() {
    static State* s = new State();
    return *s;
}

// GPU-side measurements of one sampled frame. Touched only on the immediate context's thread.
struct GpuFrame {
    enum class Stage { Idle, Measuring, Waiting } stage = Stage::Idle;
    ID3D11Query* disjoint = nullptr;
    std::vector<ID3D11Query*> stamps, occlusion;
    bool queriesFailed = false;
    uint32_t stampCount = 0, measured = 0;
    uint32_t stampFirstDraw[kMaxStamps] = {};
    struct Measured { ShaderKey vs, ps; float targetSamples; };
    std::vector<Measured> measuredDraws;
    uint64_t lastTargets = 0;
    uint32_t lastOrdinal = 0;
    int openQuery = -1;
    uint64_t frame = 0;
    uint32_t waited = 0;
    std::shared_ptr<const FrameSnapshot> snapshot;
};
GpuFrame g_gpu;

double nowSeconds() {
    State& s = state();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart - s.started.QuadPart) * s.secondsPerTick;
}

bool createQueries(ID3D11Device* device) {
    if (g_gpu.disjoint) return true;
    if (g_gpu.queriesFailed) return false;
    D3D11_QUERY_DESC desc{};
    desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    bool ok = SUCCEEDED(device->CreateQuery(&desc, &g_gpu.disjoint));
    desc.Query = D3D11_QUERY_TIMESTAMP;
    for (uint32_t i = 0; ok && i < kMaxStamps; ++i) {
        ID3D11Query* q = nullptr;
        ok = SUCCEEDED(device->CreateQuery(&desc, &q));
        if (ok) g_gpu.stamps.push_back(q);
    }
    desc.Query = D3D11_QUERY_OCCLUSION;
    for (uint32_t i = 0; ok && i < kMaxMeasured; ++i) {
        ID3D11Query* q = nullptr;
        ok = SUCCEEDED(device->CreateQuery(&desc, &q));
        if (ok) g_gpu.occlusion.push_back(q);
    }
    g_gpu.measuredDraws.resize(kMaxMeasured);
    if (!ok) {
        g_gpu.queriesFailed = true;
        RTG_LOGW("probe", "could not create GPU queries; GPU timings and coverage will be missing");
    }
    return ok;
}

void releaseQueries() {
    if (g_gpu.disjoint) g_gpu.disjoint->Release();
    for (ID3D11Query* q : g_gpu.stamps) q->Release();
    for (ID3D11Query* q : g_gpu.occlusion) q->Release();
    g_gpu = GpuFrame();
}

// The last slot is kept for the closing timestamp at Present.
inline void stamp(ID3D11DeviceContext* ctx, uint32_t firstDraw, bool closing = false) {
    if (g_gpu.stampCount >= (closing ? kMaxStamps : kMaxStamps - 1)) return;
    ctx->End(g_gpu.stamps[g_gpu.stampCount]);   // a timestamp query has no Begin
    g_gpu.stampFirstDraw[g_gpu.stampCount++] = firstDraw;
}

// Reads the finished measurements if the GPU has them all; never waits for it.
void collect(ID3D11DeviceContext* ctx) {
    GpuFrame& g = g_gpu;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
    const bool giveUp = ++g.waited > kGiveUpFrames;
    if (!giveUp && ctx->GetData(g.disjoint, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
    std::vector<UINT64> times(g.stampCount);
    std::vector<UINT64> pixels(g.measured);
    bool ready = !giveUp;
    for (uint32_t i = 0; ready && i < g.stampCount; ++i)
        ready = ctx->GetData(g.stamps[i], &times[i], sizeof(UINT64), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
    for (uint32_t i = 0; ready && i < g.measured; ++i)
        ready = ctx->GetData(g.occlusion[i], &pixels[i], sizeof(UINT64), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
    if (!ready && !giveUp) return;
    g.stage = GpuFrame::Stage::Idle;
    std::shared_ptr<const FrameSnapshot> snapshot = std::move(g.snapshot);
    if (!ready) return;

    State& s = state();
    std::string rows;
    double totalMs = 0;
    if (!dj.Disjoint && dj.Frequency && g.stampCount >= 2) {
        const double msPerTick = 1000.0 / static_cast<double>(dj.Frequency);
        char line[256];
        for (uint32_t i = 0; i + 1 < g.stampCount; ++i) {
            const double ms = static_cast<double>(times[i + 1] - times[i]) * msPerTick;
            totalMs += ms;
            const uint32_t first = g.stampFirstDraw[i], end = g.stampFirstDraw[i + 1];
            // The pass the span starts in gives it its target and kind.
            const PassRecord* pass = nullptr;
            if (snapshot)
                for (const PassRecord& p : snapshot->passes)
                    if (first >= p.firstDraw && first < p.firstDraw + p.drawCount) { pass = &p; break; }
            std::snprintf(line, sizeof(line), "%llu,%u,%u,%s,%u,%u,%d,%d,%.4f\r\n", static_cast<unsigned long long>(g.frame), first,
                          end > first ? end - first : 0, pass ? passKindName(pass->kind) : "", pass ? pass->width : 0, pass ? pass->height : 0,
                          pass && pass->colorTargets[0] ? 1 : 0, pass && pass->depthTarget ? 1 : 0, ms);
            rows += line;
        }
    }
    // Coverage: pixels that passed, as a share of the target, summed per shader for this frame.
    std::unordered_map<ShaderKey, double> coverage;
    for (uint32_t i = 0; i < g.measured; ++i) {
        const GpuFrame::Measured& m = g.measuredDraws[i];
        if (m.targetSamples <= 0) continue;
        const double fraction = static_cast<double>(pixels[i]) / static_cast<double>(m.targetSamples);
        coverage[m.vs] += fraction;
        coverage[m.ps] += fraction;
    }
    for (const auto& c : coverage) addCoverage(c.first, c.second);

    std::lock_guard<std::mutex> guard(s.lock);
    s.passRows += rows;
    if (totalMs > 0) {
        s.totals.gpuMs += totalMs;
        ++s.totals.gpuFrames;
    }
    s.totals.measuredDraws += g.measured;
}

std::string describeResource(const hook::ResourceRecord* r) {
    if (!r) return "unknown resource";
    char text[96];
    const char* format = dxgiFormatName(r->format);
    if (r->kind == 0) std::snprintf(text, sizeof(text), "buffer %u bytes", r->width);
    else if (format) std::snprintf(text, sizeof(text), "texture %ux%u %s mips %u", r->width, r->height, format, r->mips);
    else std::snprintf(text, sizeof(text), "texture %ux%u format %u mips %u", r->width, r->height, r->format, r->mips);
    return text;
}

const char* queryTypeName(uint32_t type) {
    switch (type) {
        case D3D11_QUERY_EVENT: return "event query";
        case D3D11_QUERY_OCCLUSION: return "occlusion query";
        case D3D11_QUERY_TIMESTAMP: return "timestamp query";
        case D3D11_QUERY_TIMESTAMP_DISJOINT: return "timestamp disjoint query";
        case D3D11_QUERY_PIPELINE_STATISTICS: return "pipeline statistics query";
        case D3D11_QUERY_OCCLUSION_PREDICATE: return "occlusion predicate";
        default: return "other query";
    }
}

void appendFile(const std::wstring& path, const std::string& text) {
    if (text.empty()) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"ab") != 0 || !f) return;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

double ratio(uint64_t part, uint64_t whole) { return whole ? static_cast<double>(part) / static_cast<double>(whole) : 0.0; }

std::string summaryText() {
    State& s = state();
    Totals t;
    std::vector<Readback> readbacks;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        t = s.totals;
        for (const auto& r : s.readbacks) readbacks.push_back(r.second);
    }
    Gate2Totals g;
    uint64_t analysed = 0, withScript = 0;
    size_t shadersDrawn = 0, withWorld = 0, withCamera = 0;
    {
        Analysis& a = analysis();
        std::lock_guard<std::mutex> guard(a.lock);
        g = a.gate2;
        analysed = a.framesAnalysed;
        withScript = a.framesWithScript;
        shadersDrawn = a.shaders.size();
        for (const auto& entry : a.shaders) {
            bool world = false;
            for (const auto& m : entry.second.matrices) world = world || m.second.framesVaried > 0;
            withWorld += world;
            bool camera = false;
            for (const auto& c : entry.second.cameras) camera = camera || c.second.hits >= 3;
            withCamera += camera;
        }
    }
    const double frames = t.frames ? static_cast<double>(t.frames) : 1.0;
    const double timed = t.timedFrames ? static_cast<double>(t.timedFrames) : 1.0;
    char buf[4096];
    std::string out;
    std::snprintf(buf, sizeof(buf),
        "RTG renderer frame probe\r\n"
        "game version: %s\r\n\r\n"
        "frames: %llu (%.1f fps average), sampled in full: %llu, analysed: %llu, with camera data from SQF: %llu\r\n"
        "draws per frame: %.0f (%.0f recorded on deferred contexts, %.1f command lists per frame, up to %u deferred contexts busy)\r\n"
        "shaders created while hooked: %zu; shaders seen drawing: %zu\r\n"
        "draws using a shader created BEFORE the hooks went in: %.1f %% (these cannot be identified; load the extension earlier)\r\n\r\n",
        s.gameVersion.c_str(), static_cast<unsigned long long>(t.frames), t.frameMs > 0 ? 1000.0 * frames / t.frameMs : 0.0,
        static_cast<unsigned long long>(t.sampledFrames), static_cast<unsigned long long>(analysed), static_cast<unsigned long long>(withScript),
        static_cast<double>(t.draws) / frames, static_cast<double>(t.drawsDeferred) / frames, static_cast<double>(t.commandLists) / frames,
        t.maxDeferredContexts, shaderCount(), shadersDrawn, 100.0 * ratio(t.unknownShaderDraws, t.draws));
    out += buf;
    std::snprintf(buf, sizeof(buf),
        "CPU, sampled frames only (%llu). These frames carry the probe's own timing cost: four counter reads per call.\r\n"
        "  inside hooked D3D11 calls, immediate context: %.3f ms/frame, of which our hooks: %.3f ms (%.0f ns per call, %.0f calls)\r\n"
        "  inside hooked D3D11 calls, deferred contexts: %.3f ms/frame summed over threads, of which our hooks: %.3f ms (%.0f calls)\r\n"
        "GPU, sampled frames with results (%llu): %.3f ms/frame between the first draw and Present (per pass: passes_*.csv)\r\n"
        "coverage was measured for %.1f %% of the draws in sampled frames (only draws on the immediate context can be measured)\r\n"
        "first interface draw found in %.1f %% of frames\r\n\r\n",
        static_cast<unsigned long long>(t.timedFrames), t.d3dMsImmediate / timed, t.hookMsImmediate / timed,
        t.callsImmediate ? 1.0e6 * t.hookMsImmediate / static_cast<double>(t.callsImmediate) : 0.0, static_cast<double>(t.callsImmediate) / timed,
        t.d3dMsDeferred / timed, t.hookMsDeferred / timed, static_cast<double>(t.callsDeferred) / timed,
        static_cast<unsigned long long>(t.gpuFrames), t.gpuFrames ? t.gpuMs / static_cast<double>(t.gpuFrames) : 0.0,
        100.0 * ratio(t.measuredDraws, t.sampledDraws), 100.0 * ratio(t.uiFound, t.frames));
    out += buf;
    std::snprintf(buf, sizeof(buf),
        "Our hooks by kind of call, timed frames, all contexts. Of the %.3f ms, about %.3f ms is the timing itself\r\n"
        "(an estimate: a hook that does nothing, timed in a loop), which leaves about %.3f ms for a frame that is not timed.\r\n",
        (t.hookMsImmediate + t.hookMsDeferred) / timed, t.timingMs / timed, (t.hookMsImmediate + t.hookMsDeferred - t.timingMs) / timed);
    out += buf;
    for (int g = 0; g < capture::kCallGroups; ++g) {
        const double calls = static_cast<double>(t.callsByGroup[g]);
        std::snprintf(buf, sizeof(buf), "  %-14s %8.0f calls/frame  %7.3f ms/frame  %5.0f ns per call\r\n", capture::callGroupName(g), calls / timed,
                      t.hookMsByGroup[g] / timed, calls > 0 ? 1.0e6 * t.hookMsByGroup[g] / calls : 0.0);
        out += buf;
    }
    out += "\r\n";
    std::snprintf(buf, sizeof(buf),
        "Gate 2: share of 3D draws where pass, object position and material inputs are all identified by shader_table.json\r\n"
        "  3D draws looked at: %llu\r\n"
        "  all three identified: %.1f %%   (entries marked confirmed only: %.1f %%)\r\n"
        "  pass identified: %.1f %%, position identified: %.1f %%, material inputs identified: %.1f %%\r\n"
        "  position found by the probe's own guess (not counted above until it is in the table): %.1f %%\r\n"
        "  vertex shaders with an object-matrix candidate: %zu; with a camera-matrix candidate: %zu\r\n\r\n",
        static_cast<unsigned long long>(g.draws3d), 100.0 * ratio(g.all, g.draws3d), 100.0 * ratio(g.allConfirmed, g.draws3d),
        100.0 * ratio(g.pass, g.draws3d), 100.0 * ratio(g.position, g.draws3d), 100.0 * ratio(g.material, g.draws3d),
        100.0 * ratio(g.positionGuessed, g.draws3d), withWorld, withCamera);
    out += buf;
    std::snprintf(buf, sizeof(buf), "Readbacks (Arma asking the GPU for results): %zu distinct objects, details in readbacks.csv\r\n", readbacks.size());
    out += buf;
    return out;
}

void writeFilesNow() {
    State& s = state();
    std::string frameRows, passRows, readbackCsv = "kind,what,count,first_frame,last_frame,per_frame\r\n";
    uint64_t frames = 1;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        frameRows.swap(s.frameRows);
        passRows.swap(s.passRows);
        frames = s.totals.frames ? s.totals.frames : 1;
        char line[256];
        for (const auto& r : s.readbacks) {
            std::snprintf(line, sizeof(line), "%s,%s,%llu,%llu,%llu,%.3f\r\n", r.second.kind == 0 ? "GetData" : "Map read", r.second.what.c_str(),
                          static_cast<unsigned long long>(r.second.count), static_cast<unsigned long long>(r.second.firstFrame),
                          static_cast<unsigned long long>(r.second.lastFrame), static_cast<double>(r.second.count) / static_cast<double>(frames));
            readbackCsv += line;
        }
    }
    appendFile(s.framesPath, frameRows);
    appendFile(s.passesPath, passRows);
    writeTextFile(s.folder + L"\\readbacks.csv", readbackCsv);
    writeTextFile(s.folder + L"\\shaders.json", json::write(buildShaderDraft(s.gameVersion)));
    writeTextFile(s.folder + L"\\summary.txt", summaryText());
}

void queueWrite() {
    State& s = state();
    if (s.writing.exchange(true)) return;
    jobs::run([] {
        try {
            writeFilesNow();
        } catch (...) {
            RTG_LOGE("probe", "writing the probe files failed");
        }
        state().writing.store(false);
    }, nullptr, jobs::Priority::Background);
}

class ProbeListener final : public hook::Listener {
public:
    uint32_t interests() const override {
        return hook::InterestPresent | hook::InterestDraw | hook::InterestDrawDone | hook::InterestCommandLists | hook::InterestReadbackSeen;
    }

    void onPresentBegin(IDXGISwapChain*) override {
        State& s = state();
        // The recorder ran first: the last frame is finished and published, the next one has begun.
        const capture::FrameStats st = capture::lastStats();
        ID3D11Device* device = hook::armaDevice();
        ID3D11DeviceContext* ctx = nullptr;
        if (device) device->GetImmediateContext(&ctx);

        if (ctx && g_gpu.stage == GpuFrame::Stage::Measuring) {
            stamp(ctx, st.draws, true);   // closing timestamp: everything up to Present
            ctx->End(g_gpu.disjoint);
            g_gpu.stage = GpuFrame::Stage::Waiting;
            g_gpu.waited = 0;
            g_gpu.frame = st.frameNumber;
            g_gpu.snapshot = st.full ? frameExchange().latest() : nullptr;
        } else if (ctx && g_gpu.stage == GpuFrame::Stage::Waiting) {
            collect(ctx);
        }

        if (st.frameNumber) {
            char row[1280];
            int n = std::snprintf(row, sizeof(row), "%llu,%.3f,%.3f,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u", static_cast<unsigned long long>(st.frameNumber),
                                  nowSeconds(), st.frameMs, st.full ? 1 : 0, st.draws, st.drawsDeferred, st.commandLists, st.passes, st.dispatches,
                                  st.clears, st.bufferWrites, st.drawsToBackBuffer, st.fullScreenDraws, st.depthOnlyDraws, st.drawsUnknownShader);
            for (int k = 0; k < capture::kPassKinds && n > 0 && n < static_cast<int>(sizeof(row)); ++k)
                n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%u", st.drawsByKind[k]);
            if (n > 0 && n < static_cast<int>(sizeof(row))) {
                if (st.uiFirstDraw != UINT32_MAX) n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%u", st.uiFirstDraw);
                else n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",");
            }
            if (n > 0 && n < static_cast<int>(sizeof(row))) {
                if (st.timed)
                    n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%.4f,%.4f,%.4f,%.4f,%u,%u,%u,%llu", st.d3dMsImmediate, st.d3dMsDeferred,
                                  st.hookMsImmediate, st.hookMsDeferred, st.callsImmediate, st.callsDeferred, st.deferredContexts,
                                  static_cast<unsigned long long>(st.cbBytesCopied));
                else
                    n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",,,,,,,,%llu", static_cast<unsigned long long>(st.cbBytesCopied));
            }
            if (n > 0 && n < static_cast<int>(sizeof(row)))
                n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%.3f,%u,%.3f,%u,%u", st.presentMs, st.extensionCalls, st.extensionMs,
                                   st.instancedDraws, st.instancedDrawsWithData);
            if (n > 0 && n < static_cast<int>(sizeof(row))) {
                if (st.timed) n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%.4f", st.timingMs);
                else n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",");
            }
            for (int g = 0; g < capture::kCallGroups && n > 0 && n < static_cast<int>(sizeof(row)); ++g) {
                if (st.timed) n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",%u,%.4f", st.callsByGroup[g], st.hookMsByGroup[g]);
                else n += std::snprintf(row + n, sizeof(row) - static_cast<size_t>(n), ",,");
            }
            if (n > 0 && n < static_cast<int>(sizeof(row)) - 2) std::memcpy(row + n, "\r\n", 3);
            std::lock_guard<std::mutex> guard(s.lock);
            s.frameRows += row;
            Totals& t = s.totals;
            ++t.frames;
            t.frameMs += st.frameMs;
            t.draws += st.draws;
            t.drawsDeferred += st.drawsDeferred;
            t.unknownShaderDraws += st.drawsUnknownShader;
            t.commandLists += st.commandLists;
            t.uiFound += st.uiFirstDraw != UINT32_MAX;
            if (st.full) {
                ++t.sampledFrames;
                t.sampledDraws += st.draws;
            }
            if (st.timed) {
                ++t.timedFrames;
                t.hookMsImmediate += st.hookMsImmediate;
                t.hookMsDeferred += st.hookMsDeferred;
                t.d3dMsImmediate += st.d3dMsImmediate;
                t.d3dMsDeferred += st.d3dMsDeferred;
                t.callsImmediate += st.callsImmediate;
                t.timingMs += st.timingMs;
                for (int g = 0; g < capture::kCallGroups; ++g) {
                    t.callsByGroup[g] += st.callsByGroup[g];
                    t.hookMsByGroup[g] += st.hookMsByGroup[g];
                }
                t.callsDeferred += st.callsDeferred;
                if (st.deferredContexts > t.maxDeferredContexts) t.maxDeferredContexts = st.deferredContexts;
            }
        }

        // Analysis of the full frame just published, one at a time so snapshots cannot pile up.
        if (st.full && !s.analysing.exchange(true)) {
            std::shared_ptr<const FrameSnapshot> snapshot = frameExchange().latest();
            jobs::run([snapshot] {
                try {
                    if (snapshot) analyseFrame(*snapshot);
                } catch (...) {
                    RTG_LOGE("probe", "frame analysis failed");
                }
                state().analysing.store(false);
            }, nullptr, jobs::Priority::Normal);
        }

        // The frame that has just begun: measure it on the GPU if it is a sample and the last one is read.
        if (ctx && device && capture::currentFrameSampled() && g_gpu.stage == GpuFrame::Stage::Idle && createQueries(device)) {
            g_gpu.stage = GpuFrame::Stage::Measuring;
            g_gpu.stampCount = g_gpu.measured = 0;
            g_gpu.lastTargets = ~0ull;
            g_gpu.lastOrdinal = 0;
            g_gpu.openQuery = -1;
            ctx->Begin(g_gpu.disjoint);
        }
        if (ctx) ctx->Release();

        const double now = nowSeconds();
        if (now - s.lastWrite > kWriteEverySeconds) {
            s.lastWrite = now;
            queueWrite();
        }
    }

    bool onDraw(ID3D11DeviceContext* ctx, uint32_t) override {
        if (g_gpu.stage != GpuFrame::Stage::Measuring) return true;
        const hook::BoundState* b = hook::boundState(ctx);
        if (!b || b->deferred) return true;
        const uint32_t ordinal = capture::currentDrawOrdinal();   // the recorder has already counted this draw
        const uint64_t targets = b->colorTargets[0] ^ (b->depthTarget * 31);
        if (targets != g_gpu.lastTargets) {
            g_gpu.lastTargets = targets;
            stamp(ctx, ordinal ? ordinal - 1 : 0);
        }
        g_gpu.lastOrdinal = ordinal;
        if (g_gpu.measured < kMaxMeasured) {
            GpuFrame::Measured& m = g_gpu.measuredDraws[g_gpu.measured];
            m.vs = b->proto.shaders.vs;
            m.ps = b->proto.shaders.ps;
            m.targetSamples = static_cast<float>(b->targetWidth) * static_cast<float>(b->targetHeight) * static_cast<float>(b->targetSamples);
            g_gpu.openQuery = static_cast<int>(g_gpu.measured);
            ctx->Begin(g_gpu.occlusion[g_gpu.measured]);
        }
        return true;
    }

    void onDrawDone(ID3D11DeviceContext* ctx, uint32_t) override {
        if (g_gpu.openQuery < 0) return;
        const hook::BoundState* b = hook::boundState(ctx);
        if (!b || b->deferred) return;
        ctx->End(g_gpu.occlusion[g_gpu.openQuery]);
        g_gpu.openQuery = -1;
        ++g_gpu.measured;
    }

    void onExecuteCommandList(ID3D11DeviceContext* ctx, void*) override {
        if (g_gpu.stage != GpuFrame::Stage::Measuring) return;
        // The list's draws start where the frame's count stood before the recorder merged them.
        stamp(ctx, g_gpu.lastOrdinal);
        g_gpu.lastOrdinal = capture::currentDrawOrdinal();
        g_gpu.lastTargets = ~0ull;   // whatever is drawn next on the immediate context starts a new span
    }

    void onReadback(ID3D11DeviceContext*, int kind, void* object, const void*, uint32_t) override {
        State& s = state();
        const uint64_t frame = capture::currentFrame();
        std::lock_guard<std::mutex> guard(s.lock);
        Readback& r = s.readbacks[object];
        if (r.count == 0) {
            r.kind = kind;
            r.firstFrame = frame;
            if (kind == 0) {
                const hook::QueryRecord* q = hook::liveQuery(object);
                r.what = q ? queryTypeName(q->type) : "query created before the hooks";
            } else {
                r.what = describeResource(hook::liveResource(object));
            }
        }
        ++r.count;
        r.lastFrame = frame;
    }
};

ProbeListener g_listener;
std::mutex g_startLock;

}  // namespace

void start(const std::wstring& rootFolder, const std::string& gameVersion) {
    std::lock_guard<std::mutex> guard(g_startLock);
    State& s = state();
    if (s.running.load()) return;
    s.folder = rootFolder + L"\\probe";
    CreateDirectoryW(s.folder.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stampText[32];
    swprintf_s(stampText, L"%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    s.framesPath = s.folder + L"\\probe_" + stampText + L".csv";
    s.passesPath = s.folder + L"\\passes_" + stampText + L".csv";
    s.gameVersion = gameVersion;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&s.started);
    s.secondsPerTick = 1.0 / static_cast<double>(freq.QuadPart);
    s.lastWrite = 0;
    std::string header = "frame,time_s,frame_ms,sampled,draws,draws_deferred,command_lists,passes,dispatches,clears,buffer_writes,"
                         "draws_to_backbuffer,fullscreen_draws,depth_only_draws,draws_unknown_shader";
    for (int k = 0; k < capture::kPassKinds; ++k) header += std::string(",draws_") + passKindName(static_cast<PassKind>(k));
    header += ",ui_first_draw,d3d_ms_immediate,d3d_ms_deferred,hook_ms_immediate,hook_ms_deferred,calls_immediate,calls_deferred,deferred_contexts,cb_bytes_copied,present_ms,ext_calls,ext_ms,instanced_draws,instanced_with_data,timing_ms_estimate";
    for (int g = 0; g < capture::kCallGroups; ++g) header += std::string(",calls_") + capture::callGroupName(g) + ",hook_ms_" + capture::callGroupName(g);
    header += "\r\n";
    appendFile(s.framesPath, header);
    appendFile(s.passesPath, "frame,first_draw,draws,kind,width,height,has_colour,has_depth,gpu_ms\r\n");
    setDumpFolder(s.folder + L"\\shaders");
    hook::addListener(&g_listener);
    s.running.store(true);
    RTG_LOGI("probe", "probe running; output in <profile>\\rtg_renderer\\probe");
}

void stop() {
    std::lock_guard<std::mutex> guard(g_startLock);
    State& s = state();
    if (!s.running.exchange(false)) return;
    hook::removeListener(&g_listener);
    // Queries belong to Arma's device; they are released here only if the device is still Arma's to use.
    if (hook::armaDevice()) {
        hook::Bypass bypass;
        releaseQueries();
    }
    try {
        writeFilesNow();
    } catch (...) {
        RTG_LOGE("probe", "writing the probe files failed");
    }
}

bool running() { return state().running.load(); }

void writeOutputs() {
    if (running()) queueWrite();
}

Summary summary() {
    State& s = state();
    Summary out;
    Totals t;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        t = s.totals;
    }
    Gate2Totals g;
    {
        Analysis& a = analysis();
        std::lock_guard<std::mutex> guard(a.lock);
        g = a.gate2;
    }
    out.frames = t.frames;
    out.sampledFrames = t.sampledFrames;
    out.shadersSeen = shaderCount();
    out.gate2 = ratio(g.all, g.draws3d);
    out.gate2Confirmed = ratio(g.allConfirmed, g.draws3d);
    out.sharePass = ratio(g.pass, g.draws3d);
    out.sharePosition = ratio(g.position, g.draws3d);
    out.shareMaterial = ratio(g.material, g.draws3d);
    out.sharePositionGuessed = ratio(g.positionGuessed, g.draws3d);
    out.shareUnknownShader = ratio(t.unknownShaderDraws, t.draws);
    if (t.timedFrames) {
        out.avgHookMsImmediate = t.hookMsImmediate / static_cast<double>(t.timedFrames);
        out.avgD3dMsImmediate = t.d3dMsImmediate / static_cast<double>(t.timedFrames);
    }
    if (t.callsImmediate) out.avgHookNsPerCall = 1.0e6 * t.hookMsImmediate / static_cast<double>(t.callsImmediate);
    return out;
}

}  // namespace rtg::probe
