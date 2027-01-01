// Packages 6-9: the renderer. One thread of its own drives the frame; job workers on the other
// cores build instance data, load geometry and textures, and record the command lists in parallel.
//
// A frame, on the GPU:
//   cull pass 0   every instance and cluster against the frustum and last frame's depth pyramid
//   draw pass 0   what passed (ExecuteIndirect, one argument list per material bin)
//   pyramid       built from the depth of pass 0
//   cull pass 1   what pass 0 held back, against this frame's pyramid
//   draw pass 1   the rest; pyramid again for the next frame; glass
//   effects       captured particle / decal draws in Arma's order (only what the table confirms)
//   finish        image handed to the shell (d3d12/interop.h)
//
// Depth: Arma's own projection is used as it is, so depth values match Arma's and the comparison
// direction is taken from the matrix. Moving to reversed depth is stage 2.
#include "render/renderer.h"
#include "render/gpu.h"
#include "render/lighting.h"
#include "render/moving.h"
#include "render/scene.h"
#include "render/smaa.h"
#include "render/thread_stats.h"

#include "core/config.h"
#include "core/jobs.h"
#include "core/log.h"
#include "cutover/policy.h"
#include "d3d12/image_diff.h"
#include "d3d12/interop.h"
#include "d3d12/shell_internal.h"
#include "d3d12/shell_util.h"
#include "hook/hooks.h"
#include "probe/shader_table.h"
#include "safety/safety.h"
#include "viewmodes/view_state.h"
#include "world/map_db.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>

namespace rtg {
namespace render {
namespace {

constexpr uint32_t kMaxEffectLists = 4;
constexpr uint32_t kListCull0 = 0, kListDraw0 = 1, kListCull1 = 2, kListDraw1 = 3, kListFinish = 4, kListEffects = 5;
constexpr uint32_t kMaxLists = kListEffects + kMaxEffectLists;
constexpr uint32_t kTimersPerFrame = 8;
constexpr uint32_t kMaxDraws[BinCount] = {1u << 18, 1u << 17, 1u << 14};
constexpr uint32_t kMaxCandidates = 1u << 20;
constexpr uint32_t kMaxRetest = 1u << 21;
constexpr DXGI_FORMAT kMotionFormat = DXGI_FORMAT_R16G16_FLOAT;
constexpr uint32_t kShutdownWaitMs = 2000;
constexpr uint32_t kFrameWaitMs = 60000;
constexpr D3D12_RESOURCE_STATES kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr D3D12_RESOURCE_STATES kIndirect = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
constexpr D3D12_RESOURCE_STATES kNpsr = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

enum PsoKind { PsoOpaque, PsoAlphaTest, PsoBlend, PsoEffectAlpha, PsoEffectAdditive, PsoCount };

struct FrameRes {
    ComPtr<ID3D12CommandAllocator> alloc[kMaxLists];
    UploadRing ring;
    uint64_t serial = 0;                 // frame fence value of its last use
    Buffer counterReadback, timerReadback;
    bool hasReadback = false;
    uint32_t instanceTotal = 0;
    uint32_t movingSrv = kNone, dynamicsSrv = kNone, bonesSrv = kNone, effectSrv = kNone;
};

struct Targets {
    ComPtr<D3D12MA::Allocation> color, motion, depth, hiz;
    ComPtr<ID3D12DescriptorHeap> rtvHeap, dsvHeap;
    uint32_t width = 0, height = 0, hizWidth = 0, hizHeight = 0, hizMips = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint64_t generation = ~0ull;
    uint32_t depthSrv = kNone, hizSrv = kNone;
    uint32_t hizMipSrv[16], hizMipUav[16];
    uint64_t colorBusyUntil = 0;         // shell copy that must finish before the colour target is drawn again
    bool hizValid = false;               // holds a full frame's depth from the frame before
};

struct Camera {
    float viewProj[16] = {};
    float position[3] = {};              // render space
    bool reversedZ = false;               // direction of the depth we draw with
    bool armaReversedZ = false;           // direction of Arma's own depth
    float toArmaScale = 1, toArmaBias = 0;   // Arma's depth = ours * scale + bias
    float projScale = 0;
};

struct EffectDraw { uint32_t item, firstIndex, indexCount; bool additive; };

void mul44(const float* a, const float* b, float* out) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
        }
    }
}

bool isSrgb(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

}  // namespace
}  // namespace render

using namespace render;

struct Renderer::Impl {
    Gpu gpu;
    Scene scene;
    MotionTracker tracker;
    Smaa smaa;
    bool smaaAvailable = false;
    uint32_t colorSrv = kNone;            // the colour target as a texture, for passes that read it
    MovingFrame moving;
    ID3D12CommandQueue* queue = nullptr;
    ComPtr<ID3D12Fence> frameFence;
    HANDLE fenceEvent = nullptr;
    uint64_t serial = 0;
    FrameRes frames[kFrameCount];
    ComPtr<ID3D12GraphicsCommandList> lists[kMaxLists];
    Targets targets;

    ComPtr<ID3D12RootSignature> rootSig;
    ComPtr<ID3D12PipelineState> psoCullInstances, psoCullClusters, psoCullArgs, psoHiZ;
    ComPtr<ID3D12PipelineState> psoDraw[2][PsoCount];   // [reversed depth][kind], made on first use
    DXGI_FORMAT psoFormat = DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D12CommandSignature> sigDraw, sigDispatch;
    std::vector<uint8_t> vsWorld, psWorld, psAlpha, psBlend, psEffect;
    ComPtr<ID3D12QueryHeap> timerHeap;

    Buffer draws, args, counters, candidates0, candidates1, retest, dispatchArgs;
    uint32_t drawsSrv = kNone, drawsUav = kNone, argsUav = kNone, countersUav = kNone, candidates0Uav = kNone,
             candidates1Uav = kNone, retestUav = kNone, dispatchArgsUav = kNone;
    uint32_t binBase[2 * BinCount] = {};
    uint32_t totalDrawSlots = 0;

    // Previous frame, for motion vectors and the first culling pass.
    float prevViewProj[16] = {};
    double prevStaticOffset[3] = {};
    bool havePrev = false;
    float prevTime = 0;
    bool warnedAxes = false, warnedProjection = false;

    std::thread thread;
    HANDLE wakeEvent = nullptr;
    std::atomic<bool> stop{false};
    std::atomic<bool> allowPartial{false};
    bool lastReversedZ = false;
    std::mutex frameMutex;               // renderFrame is one at a time
    mutable std::mutex statsMutex;
    Stats stats;
    DetailedStats detailed;
    bool failed = false;

    bool init(ID3D12Device* device);
    void shutdown();
    void threadMain();
    void logReport();
    bool createPipelines();
    bool createWorkBuffers();
    ID3D12PipelineState* drawPso(bool reversed, PsoKind kind);
    bool ensureTargets(const interop::TargetInfo& info);
    bool computeCamera(const FrameSnapshot& frame, Camera& cam, SpaceInfo& space);
    bool waitForSerial(uint64_t value, uint32_t maxMs);
    void readBack(FrameRes& fr);
    void renderFrame(const FrameSnapshot& frame);
    void notHandled(const FrameSnapshot& frame, const char* reason);
    void fail(const char* what);

    struct FrameCtx {
        FrameRes* fr = nullptr;
        D3D12_GPU_VIRTUAL_ADDRESS constants = 0;
        const FrameConstants* fc = nullptr;
        bool reversed = false;
        bool smaa = false;                // the shell is handed smaa.output() instead of the colour target
        uint32_t timerBase = 0;
        const std::vector<EffectDraw>* effects = nullptr;
        uint32_t staticCount = 0;
    };
    void beginList(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void bindTargets(ID3D12GraphicsCommandList* cmd);
    void buildHiZ(ID3D12GraphicsCommandList* cmd);
    void recordCull0(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void recordDraw0(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void recordCull1(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void recordDraw1(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void recordEffects(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx, uint32_t first, uint32_t count);
    void recordFinish(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx);
    void drawBins(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx, uint32_t pass, uint32_t firstBin, uint32_t lastBin);
    void timestamp(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx, uint32_t index) {
        cmd->EndQuery(timerHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ctx.timerBase + index);
    }
};

// -------------------------------------------------------------------------------------------------
// Set-up

bool Renderer::Impl::init(ID3D12Device* device) {
    queue = interop::queue12();
    if (!device || !queue || !gpu.init(device)) return false;
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&frameFence)))) return false;
    fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    D3D12_QUERY_HEAP_DESC qd = {};
    qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qd.Count = kFrameCount * kTimersPerFrame;
    if (FAILED(device->CreateQueryHeap(&qd, IID_PPV_ARGS(&timerHeap)))) return false;
    for (FrameRes& fr : frames) {
        for (auto& a : fr.alloc) {
            if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)))) return false;
        }
        if (!fr.ring.init(gpu, kUploadRingBytes) ||
            !gpu.createBuffer(kCounterCount * 4, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK,
                              L"rtg counter readback", fr.counterReadback) ||
            !gpu.createBuffer(kTimersPerFrame * 8, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK,
                              L"rtg timer readback", fr.timerReadback)) return false;
        fr.movingSrv = gpu.allocSlot();
        fr.dynamicsSrv = gpu.allocSlot();
        fr.bonesSrv = gpu.allocSlot();
        fr.effectSrv = gpu.allocSlot();
    }
    for (auto& l : lists) {
        if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames[0].alloc[0].Get(), nullptr, IID_PPV_ARGS(&l)))) return false;
        l->Close();
    }
    if (!createPipelines() || !createWorkBuffers() || !scene.init(gpu)) return false;
    smaaAvailable = smaa.init(gpu, rootSig.Get());
    if (!smaaAvailable) RTG_LOGW("render", "SMAA not available; fx.smaa has no effect");
    if (!imagediff::init(device)) RTG_LOGW("render", "image-difference tool not available");
    if (interop::caps().meshShaders) RTG_LOGI("render", "mesh shaders available; this build draws with ExecuteIndirect only");
    stop = false;
    thread = std::thread([this] { threadMain(); });
    return true;
}

void Renderer::Impl::shutdown() {
    stop = true;
    if (wakeEvent) SetEvent(wakeEvent);
    if (thread.joinable()) thread.join();
    {
        std::lock_guard<std::mutex> lock(frameMutex);
        if (queue && frameFence) {
            // Everything submitted must finish before the objects it uses go away.
            queue->Signal(frameFence.Get(), ++serial);
            if (!waitForSerial(serial, kShutdownWaitMs)) RTG_LOGW("render", "GPU still busy at shutdown");
        }
        imagediff::shutdown();
        smaa.shutdown(gpu);
        smaaAvailable = false;
        colorSrv = kNone;
        scene.shutdown();
        targets = Targets();
        for (Buffer* b : {&draws, &args, &counters, &candidates0, &candidates1, &retest, &dispatchArgs}) *b = Buffer();
        for (FrameRes& fr : frames) {
            for (auto& a : fr.alloc) a.Reset();
            fr.ring.shutdown();
            fr.counterReadback = Buffer();
            fr.timerReadback = Buffer();
        }
        for (auto& l : lists) l.Reset();
        gpu.shutdown();
    }
    if (fenceEvent) CloseHandle(fenceEvent);
    if (wakeEvent) CloseHandle(wakeEvent);
    fenceEvent = wakeEvent = nullptr;
}

bool Renderer::Impl::createPipelines() {
    ID3D12Device* device = gpu.device;
    // One root signature for everything: frame constants, eight root constants, and the descriptor
    // heap indexed directly by the shaders (shader model 6.6).
    D3D12_ROOT_PARAMETER1 params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.Num32BitValues = 8;
    D3D12_STATIC_SAMPLER_DESC samplers[3] = {};
    samplers[0].Filter = D3D12_FILTER_ANISOTROPIC;
    samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[0].MaxAnisotropy = settings().quality >= 2 ? 16u : settings().quality == 1 ? 8u : 4u;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[0].ShaderRegister = 0;
    samplers[1] = samplers[0];
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].MaxAnisotropy = 1;
    samplers[1].ShaderRegister = 1;
    samplers[2] = samplers[1];
    samplers[2].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[2].ShaderRegister = 2;
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
    rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    rs.Desc_1_1.NumParameters = 2;
    rs.Desc_1_1.pParameters = params;
    rs.Desc_1_1.NumStaticSamplers = 3;
    rs.Desc_1_1.pStaticSamplers = samplers;
    rs.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED;
    ComPtr<ID3DBlob> blob, error;
    if (FAILED(D3D12SerializeVersionedRootSignature(&rs, &blob, &error)) ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rootSig)))) {
        RTG_LOGE("render", "root signature could not be created");
        return false;
    }

    const auto computePso = [&](const char* name, ComPtr<ID3D12PipelineState>& out) {
        const std::vector<uint8_t> cs = shell::loadShaderBlob(name);
        if (cs.empty()) return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC d = {};
        d.pRootSignature = rootSig.Get();
        d.CS = {cs.data(), cs.size()};
        if (FAILED(device->CreateComputePipelineState(&d, IID_PPV_ARGS(&out)))) {
            RTG_LOGE("render", "compute pipeline %s could not be created", name);
            return false;
        }
        return true;
    };
    if (!computePso("cull_instances_cs", psoCullInstances) || !computePso("cull_clusters_cs", psoCullClusters) ||
        !computePso("cull_args_cs", psoCullArgs) || !computePso("hiz_build_cs", psoHiZ)) return false;
    vsWorld = shell::loadShaderBlob("world_vs");
    psWorld = shell::loadShaderBlob("world_ps");
    psAlpha = shell::loadShaderBlob("world_alpha_ps");
    psBlend = shell::loadShaderBlob("world_blend_ps");
    psEffect = shell::loadShaderBlob("effect_ps");
    if (vsWorld.empty() || psWorld.empty() || psAlpha.empty() || psBlend.empty() || psEffect.empty()) return false;

    // Indirect draws: each command sets root constant 0 (its draw slot) and draws one cluster.
    D3D12_INDIRECT_ARGUMENT_DESC drawArgs[2] = {};
    drawArgs[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    drawArgs[0].Constant.RootParameterIndex = 1;
    drawArgs[0].Constant.DestOffsetIn32BitValues = 0;
    drawArgs[0].Constant.Num32BitValuesToSet = 1;
    drawArgs[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    D3D12_COMMAND_SIGNATURE_DESC sd = {};
    sd.ByteStride = sizeof(GpuDrawArgs);
    sd.NumArgumentDescs = 2;
    sd.pArgumentDescs = drawArgs;
    D3D12_INDIRECT_ARGUMENT_DESC dispatchArg = {};
    dispatchArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
    D3D12_COMMAND_SIGNATURE_DESC dd = {};
    dd.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
    dd.NumArgumentDescs = 1;
    dd.pArgumentDescs = &dispatchArg;
    if (FAILED(device->CreateCommandSignature(&sd, rootSig.Get(), IID_PPV_ARGS(&sigDraw))) ||
        FAILED(device->CreateCommandSignature(&dd, nullptr, IID_PPV_ARGS(&sigDispatch)))) {
        RTG_LOGE("render", "command signatures could not be created");
        return false;
    }
    return true;
}

ID3D12PipelineState* Renderer::Impl::drawPso(bool reversed, PsoKind kind) {
    ComPtr<ID3D12PipelineState>& slot = psoDraw[reversed ? 1 : 0][kind];
    if (slot) return slot.Get();
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
    d.pRootSignature = rootSig.Get();
    d.VS = {vsWorld.data(), vsWorld.size()};
    const std::vector<uint8_t>& ps = kind == PsoOpaque ? psWorld : kind == PsoAlphaTest ? psAlpha : kind == PsoBlend ? psBlend : psEffect;
    d.PS = {ps.data(), ps.size()};
    d.SampleMask = 0xFFFFFFFFu;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    // Arma's winding per mesh is not known yet, so nothing is culled by facing. Costs some fill; safe.
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    const bool blended = kind >= PsoBlend;
    D3D12_RENDER_TARGET_BLEND_DESC& b = d.BlendState.RenderTarget[0];
    d.BlendState.IndependentBlendEnable = TRUE;
    b.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    if (blended) {
        b.BlendEnable = TRUE;
        // Effects output premultiplied colour; glass does not.
        b.SrcBlend = kind == PsoBlend ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE;
        b.DestBlend = kind == PsoEffectAdditive ? D3D12_BLEND_ONE : D3D12_BLEND_INV_SRC_ALPHA;
        b.BlendOp = D3D12_BLEND_OP_ADD;
        b.SrcBlendAlpha = D3D12_BLEND_ZERO;
        b.DestBlendAlpha = D3D12_BLEND_ONE;
        b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    }
    // Motion vectors come from solid surfaces only.
    d.BlendState.RenderTarget[1].RenderTargetWriteMask = blended ? 0 : D3D12_COLOR_WRITE_ENABLE_ALL;
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = blended ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = reversed ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 2;
    d.RTVFormats[0] = psoFormat;
    d.RTVFormats[1] = kMotionFormat;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    d.SampleDesc.Count = 1;
    if (FAILED(gpu.device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&slot)))) {
        RTG_LOGE("render", "draw pipeline %d could not be created", static_cast<int>(kind));
        return nullptr;
    }
    return slot.Get();
}

bool Renderer::Impl::createWorkBuffers() {
    uint32_t base = 0;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        for (uint32_t bin = 0; bin < BinCount; ++bin) {
            binBase[pass * BinCount + bin] = base;
            base += kMaxDraws[bin];
        }
    }
    totalDrawSlots = base;
    const D3D12_RESOURCE_FLAGS uav = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const D3D12_HEAP_TYPE heap = D3D12_HEAP_TYPE_DEFAULT;
    if (!gpu.createBuffer(uint64_t(totalDrawSlots) * sizeof(GpuDraw), uav, kUav, heap, L"rtg draws", draws) ||
        !gpu.createBuffer(uint64_t(totalDrawSlots) * sizeof(GpuDrawArgs), uav, kUav, heap, L"rtg draw args", args) ||
        !gpu.createBuffer(kCounterCount * 4, uav, kUav, heap, L"rtg counters", counters) ||
        !gpu.createBuffer(uint64_t(kMaxCandidates) * 8, uav, kUav, heap, L"rtg candidates 0", candidates0) ||
        !gpu.createBuffer(uint64_t(kMaxCandidates) * 8, uav, kUav, heap, L"rtg candidates 1", candidates1) ||
        !gpu.createBuffer(uint64_t(kMaxRetest) * 4, uav, kUav, heap, L"rtg retest", retest) ||
        !gpu.createBuffer(3 * sizeof(D3D12_DISPATCH_ARGUMENTS), uav, kIndirect, heap, L"rtg dispatch args", dispatchArgs)) return false;
    drawsSrv = gpu.allocSlot();
    drawsUav = gpu.allocSlot();
    argsUav = gpu.allocSlot();
    countersUav = gpu.allocSlot();
    candidates0Uav = gpu.allocSlot();
    candidates1Uav = gpu.allocSlot();
    retestUav = gpu.allocSlot();
    dispatchArgsUav = gpu.allocSlot();
    gpu.structuredSrv(drawsSrv, draws.res(), 0, totalDrawSlots, sizeof(GpuDraw));
    gpu.structuredUav(drawsUav, draws.res(), totalDrawSlots, sizeof(GpuDraw));
    gpu.structuredUav(argsUav, args.res(), totalDrawSlots, sizeof(GpuDrawArgs));
    gpu.structuredUav(countersUav, counters.res(), kCounterCount, 4);
    gpu.structuredUav(candidates0Uav, candidates0.res(), kMaxCandidates, 8);
    gpu.structuredUav(candidates1Uav, candidates1.res(), kMaxCandidates, 8);
    gpu.structuredUav(retestUav, retest.res(), kMaxRetest, 4);
    gpu.structuredUav(dispatchArgsUav, dispatchArgs.res(), 3, sizeof(D3D12_DISPATCH_ARGUMENTS));
    return true;
}

bool Renderer::Impl::ensureTargets(const interop::TargetInfo& info) {
    Targets& t = targets;
    if (t.color && t.generation == info.generation) return true;
    // The GPU may still be drawing into the old ones.
    gpu.retire(t.color);
    gpu.retire(t.motion);
    gpu.retire(t.depth);
    gpu.retire(t.hiz);
    // Fresh descriptor slots every time: frames still in flight read the old views through the old slots.
    if (t.depthSrv != kNone) {
        gpu.freeSlot(t.depthSrv);
        gpu.freeSlot(t.hizSrv);
        for (uint32_t i = 0; i < 16; ++i) {
            gpu.freeSlot(t.hizMipSrv[i]);
            gpu.freeSlot(t.hizMipUav[i]);
        }
    }
    t.depthSrv = gpu.allocSlot();
    t.hizSrv = gpu.allocSlot();
    for (uint32_t i = 0; i < 16; ++i) {
        t.hizMipSrv[i] = gpu.allocSlot();
        t.hizMipUav[i] = gpu.allocSlot();
    }
    if (!t.rtvHeap) {
        D3D12_DESCRIPTOR_HEAP_DESC hd = {};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hd.NumDescriptors = 2;
        D3D12_DESCRIPTOR_HEAP_DESC dd = {};
        dd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dd.NumDescriptors = 1;
        if (FAILED(gpu.device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&t.rtvHeap))) ||
            FAILED(gpu.device->CreateDescriptorHeap(&dd, IID_PPV_ARGS(&t.dsvHeap)))) return false;
    }
    // The shell's copy queue may still be reading the image it was last handed; those two stay alive
    // until that queue has finished what it has.
    if (t.color) interop::detail::retire(t.color);
    smaa.dropOutput();
    t.color.Reset(); t.motion.Reset(); t.depth.Reset(); t.hiz.Reset();
    t.width = info.width;
    t.height = info.height;
    t.format = static_cast<DXGI_FORMAT>(info.format);
    t.generation = info.generation;
    t.hizValid = false;
    t.colorBusyUntil = 0;
    havePrev = false;

    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = t.width;
    d.Height = t.height;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Format = t.format;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear = {};
    clear.Format = t.format;
    clear.Color[3] = 1.0f;
    if (!gpu.createTexture(d, D3D12_RESOURCE_STATE_COPY_SOURCE, &clear, L"rtg colour", t.color)) return false;
    d.Format = kMotionFormat;
    clear = {};
    clear.Format = kMotionFormat;
    if (!gpu.createTexture(d, D3D12_RESOURCE_STATE_RENDER_TARGET, &clear, L"rtg motion", t.motion)) return false;
    d.Format = DXGI_FORMAT_R32_TYPELESS;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    // No optimised clear value: the clear depth depends on the direction Arma's projection uses.
    if (!gpu.createTexture(d, D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr, L"rtg depth", t.depth)) return false;
    t.hizWidth = std::max(1u, t.width / 2);
    t.hizHeight = std::max(1u, t.height / 2);
    t.hizMips = 1;
    while (t.hizMips < 16 && ((t.hizWidth >> t.hizMips) > 0 || (t.hizHeight >> t.hizMips) > 0)) ++t.hizMips;
    d.Width = t.hizWidth;
    d.Height = t.hizHeight;
    d.MipLevels = static_cast<UINT16>(t.hizMips);
    d.Format = DXGI_FORMAT_R32_FLOAT;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (!gpu.createTexture(d, kNpsr, nullptr, L"rtg depth pyramid", t.hiz)) return false;

    ID3D12Device* device = gpu.device;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = t.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(t.color->GetResource(), nullptr, rtv);
    rtv.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    device->CreateRenderTargetView(t.motion->GetResource(), nullptr, rtv);
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(t.depth->GetResource(), &dsv, t.dsvHeap->GetCPUDescriptorHandleForHeapStart());
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(t.depth->GetResource(), &srv, gpu.slotCpu(t.depthSrv));
    srv.Texture2D.MipLevels = t.hizMips;
    device->CreateShaderResourceView(t.hiz->GetResource(), &srv, gpu.slotCpu(t.hizSrv));
    for (uint32_t m = 0; m < t.hizMips; ++m) {
        srv.Texture2D.MostDetailedMip = m;
        srv.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(t.hiz->GetResource(), &srv, gpu.slotCpu(t.hizMipSrv[m]));
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
        uav.Format = DXGI_FORMAT_R32_FLOAT;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = m;
        device->CreateUnorderedAccessView(t.hiz->GetResource(), nullptr, &uav, gpu.slotCpu(t.hizMipUav[m]));
    }
    // A fresh slot each time: frames still in flight read the old view through the old slot.
    gpu.freeSlot(colorSrv);
    colorSrv = gpu.allocSlot();
    device->CreateShaderResourceView(t.color->GetResource(), nullptr, gpu.slotCpu(colorSrv));
    if (psoFormat != t.format) {
        // Pipelines carry the colour format. The old ones may be in lists still running.
        for (auto& row : psoDraw) {
            for (auto& p : row) {
                gpu.retire(p);
                p.Reset();
            }
        }
        psoFormat = t.format;
    }
    RTG_LOGI("render", "targets %ux%u, depth pyramid %ux%u with %u levels", t.width, t.height, t.hizWidth, t.hizHeight, t.hizMips);
    return true;
}

// Works out the camera from what the probe recovered, and how Arma's render space sits in the map.
bool Renderer::Impl::computeCamera(const FrameSnapshot& frame, Camera& cam, SpaceInfo& space) {
    const float* v = frame.camera.view.m.data();
    float p[16];
    std::memcpy(p, frame.camera.proj.m.data(), sizeof(p));
    // NaN passes every comparison below, so the inputs are checked first.
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(v[i]) || !std::isfinite(p[i])) return false;
    }
    // Perspective only: w must come from view depth.
    const float wz = p[11];
    if (std::fabs(wz) < 1e-6f || std::fabs(p[5]) < 1e-6f) return false;
    // Depth direction: compare depth close to the camera and far away, both in front of it.
    const float sign = wz > 0 ? 1.0f : -1.0f;
    const auto depthAt = [&](float distance) { return (p[10] * sign * distance + p[14]) / (wz * sign * distance); };
    cam.armaReversedZ = depthAt(1.0f) > depthAt(1000.0f);
    cam.reversedZ = cam.armaReversedZ;
    cam.toArmaScale = 1.0f;
    cam.toArmaBias = 0.0f;
    if (fxLevel(Fx::ReversedDepth) > 0) {
        // Arma's depth at a distance is a + b / distance. Ours becomes alpha / distance + beta, 1 at
        // Arma's near plane and 0 at Arma's far plane, which keeps float precision over the whole range.
        // Both are linear in 1 / distance, so ours converts back exactly.
        //
        // Fair play: Arma's far plane follows the server's view distance, and it stays OUR far plane:
        // nothing is drawn beyond what every other player sees. (Only if Arma's own projection has no
        // far plane does ours have none.) Drawing past it needs a server-side opt-in, not a client setting.
        const float a = p[10] / wz, b = p[14] / (wz * sign);
        const float nearPlane = cam.armaReversedZ ? b / (1.0f - a) : -b / a;
        const float farPlane = cam.armaReversedZ ? -b / a : b / (1.0f - a);
        if (std::isfinite(nearPlane) && nearPlane > 1e-4f && nearPlane < 100.0f) {
            float alpha = nearPlane, beta = 0.0f;
            if (std::isfinite(farPlane) && farPlane > nearPlane * 2.0f) {
                alpha = nearPlane * farPlane / (farPlane - nearPlane);
                beta = -nearPlane / (farPlane - nearPlane);
            }
            p[2] = p[6] = 0.0f;
            p[10] = beta * wz;
            p[14] = alpha * std::fabs(wz);
            cam.reversedZ = true;
            // 1 / distance = (ours - beta) / alpha, so arma = a + b * (ours - beta) / alpha.
            cam.toArmaScale = b / alpha;
            cam.toArmaBias = a - b * beta / alpha;
        }
    }
    if (cam.reversedZ != lastReversedZ) {
        // Last frame's depth pyramid and matrices are in the other convention: start afresh.
        lastReversedZ = cam.reversedZ;
        havePrev = false;
        targets.hizValid = false;
    }
    mul44(v, p, cam.viewProj);
    for (float f : cam.viewProj) {
        if (!std::isfinite(f)) return false;
    }
    cam.projScale = 0.5f * static_cast<float>(targets.height) * std::fabs(p[5]);
    // Camera position: view = [R 0; T 1] with row vectors, so position = -T * transpose(R).
    for (int j = 0; j < 3; ++j) cam.position[j] = -(v[12] * v[j * 4 + 0] + v[13] * v[j * 4 + 1] + v[14] * v[j * 4 + 2]);

    // Map objects can only be placed if render space is the map turned to (east, up, north). The
    // script's camera direction and up vector, pushed through Arma's view matrix, must come out as
    // "straight ahead" and "up"; otherwise we do not know the space and draw no map objects.
    const float3 dir = frame.script.cameraDir, up = frame.script.cameraUp;
    const float d[3] = {dir.x, dir.z, dir.y}, u[3] = {up.x, up.z, up.y};
    float dv[3], uv[3];
    for (int i = 0; i < 3; ++i) {
        dv[i] = d[0] * v[0 + i] + d[1] * v[4 + i] + d[2] * v[8 + i];
        uv[i] = u[0] * v[0 + i] + u[1] * v[4 + i] + u[2] * v[8 + i];
    }
    space.axesValid = std::fabs(dv[2]) > 0.98f && uv[1] > 0.98f && dv[2] * sign > 0;
    const WorldPos& o = frame.camera.origin;
    space.staticOffset[0] = double(cam.position[0]) - o.x;
    space.staticOffset[1] = double(cam.position[1]) - o.z;
    space.staticOffset[2] = double(cam.position[2]) - o.y;
    if (!space.axesValid && !warnedAxes) {
        warnedAxes = true;
        RTG_LOGW("render", "Arma's view matrix does not agree with the script camera (forward %.2f %.2f %.2f, up %.2f %.2f %.2f); "
                           "map objects are not drawn until it does", dv[0], dv[1], dv[2], uv[0], uv[1], uv[2]);
    }
    return true;
}

// False when the GPU has not got there within the time allowed. That happens when Arma stops
// drawing (alt-tab, loading): our last image then waits for Arma's side to let go of the shared
// texture, and nothing here may hang on it, least of all at exit.
bool Renderer::Impl::waitForSerial(uint64_t value, uint32_t maxMs) {
    if (frameFence->GetCompletedValue() >= value) return true;
    if (FAILED(frameFence->SetEventOnCompletion(value, fenceEvent))) return false;
    for (uint32_t waited = 0; waited < maxMs; waited += 50) {
        if (WaitForSingleObject(fenceEvent, 50) == WAIT_OBJECT_0) return true;
        if (stop && maxMs > kShutdownWaitMs) return false;
    }
    return frameFence->GetCompletedValue() >= value;
}

// Results of the frame this frame resource was last used for.
void Renderer::Impl::readBack(FrameRes& fr) {
    if (!fr.hasReadback) return;
    fr.hasReadback = false;
    uint32_t c[kCounterCount] = {};
    uint64_t t[kTimersPerFrame] = {};
    void* mapped = nullptr;
    D3D12_RANGE range = {0, sizeof(c)};
    const D3D12_RANGE none = {0, 0};
    if (SUCCEEDED(fr.counterReadback.res()->Map(0, &range, &mapped))) {
        std::memcpy(c, mapped, sizeof(c));
        fr.counterReadback.res()->Unmap(0, &none);
    }
    range.End = sizeof(t);
    if (SUCCEEDED(fr.timerReadback.res()->Map(0, &range, &mapped))) {
        std::memcpy(t, mapped, sizeof(t));
        fr.timerReadback.res()->Unmap(0, &none);
    }
    UINT64 frequency = 0;
    queue->GetTimestampFrequency(&frequency);
    std::lock_guard<std::mutex> lock(statsMutex);
    double total = 0;
    for (uint32_t s = 0; s < StageCount; ++s) {
        const double ms = (frequency && t[s + 1] >= t[s]) ? double(t[s + 1] - t[s]) * 1000.0 / double(frequency) : 0.0;
        detailed.gpuStageMs[s] = ms;
        total += ms;
    }
    uint32_t drawn = 0, dropped = 0;
    for (uint32_t i = 0; i < 2 * BinCount; ++i) {
        const uint32_t limit = kMaxDraws[i % BinCount];
        drawn += std::min(c[kCounterDraws + i], limit);
        if (c[kCounterDraws + i] > limit) dropped += c[kCounterDraws + i] - limit;
    }
    if (c[kCounterCandidates0] > kMaxCandidates) dropped += c[kCounterCandidates0] - kMaxCandidates;
    if (c[kCounterCandidates1] > kMaxCandidates) dropped += c[kCounterCandidates1] - kMaxCandidates;
    detailed.clustersDrawn = drawn;
    detailed.drawsDropped = dropped;
    detailed.instancesVisible = c[kCounterVisibleInstances];
    stats.gpuMs = total;
    stats.instancesDrawn = c[kCounterVisibleInstances];
    stats.instancesCulled = fr.instanceTotal > c[kCounterVisibleInstances] ? fr.instanceTotal - c[kCounterVisibleInstances] : 0;
}

void Renderer::Impl::fail(const char* what) {
    failed = true;
    safety::trip(safety::OffReason::D3D12Unavailable, what);
}

void Renderer::Impl::notHandled(const FrameSnapshot& frame, const char* reason) {
    // Tells the shell there is no new image for this frame: Arma's stays on screen.
    interop::submitSceneCopy(nullptr, nullptr, 0, frame.frameNumber, false);
    std::lock_guard<std::mutex> lock(statsMutex);
    detailed.frame = frame.frameNumber;
    detailed.imageComplete = false;
    detailed.reason = reason;
}

// -------------------------------------------------------------------------------------------------
// Command lists. Each list starts from states the one before it leaves; they are recorded in
// parallel and executed in order.
//
//   resource        at frame start   during draws       at frame end
//   colour          COPY_SOURCE      RENDER_TARGET      COPY_SOURCE (the shell copies from it)
//   depth           DEPTH_WRITE      DEPTH_WRITE        DEPTH_WRITE (pyramid builds read it in between)
//   draws           UAV              shader resource    UAV
//   args, counters  UAV              INDIRECT_ARGUMENT  UAV
//   dispatch args   INDIRECT         INDIRECT           INDIRECT

void Renderer::Impl::beginList(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    ID3D12DescriptorHeap* heaps[] = {gpu.resourceHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);   // before the root signature: shaders index this heap directly
    cmd->SetComputeRootSignature(rootSig.Get());
    cmd->SetGraphicsRootSignature(rootSig.Get());
    cmd->SetComputeRootConstantBufferView(0, ctx.constants);
    cmd->SetGraphicsRootConstantBufferView(0, ctx.constants);
}

void Renderer::Impl::bindTargets(ID3D12GraphicsCommandList* cmd) {
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = targets.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = targets.dsvHeap->GetCPUDescriptorHandleForHeapStart();
    cmd->OMSetRenderTargets(2, &rtv, TRUE, &dsv);
    const D3D12_VIEWPORT vp = {0, 0, static_cast<float>(targets.width), static_cast<float>(targets.height), 0, 1};
    const D3D12_RECT scissor = {0, 0, static_cast<LONG>(targets.width), static_cast<LONG>(targets.height)};
    cmd->RSSetViewports(1, &vp);
    cmd->RSSetScissorRects(1, &scissor);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D12_INDEX_BUFFER_VIEW ib = scene.indexView();
    cmd->IASetIndexBuffer(&ib);
}

// Depth must be in DEPTH_WRITE on entry and is put back.
void Renderer::Impl::buildHiZ(ID3D12GraphicsCommandList* cmd) {
    ID3D12Resource* depth = targets.depth->GetResource();
    ID3D12Resource* hiz = targets.hiz->GetResource();
    D3D12_RESOURCE_BARRIER b = transitionBarrier(depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, kNpsr);
    cmd->ResourceBarrier(1, &b);
    cmd->SetPipelineState(psoHiZ.Get());
    uint32_t srcW = targets.width, srcH = targets.height;
    for (uint32_t m = 0; m < targets.hizMips; ++m) {
        const uint32_t dstW = std::max(1u, targets.hizWidth >> m), dstH = std::max(1u, targets.hizHeight >> m);
        b = transitionBarrier(hiz, kNpsr, kUav, m);
        cmd->ResourceBarrier(1, &b);
        const uint32_t c[6] = {m == 0 ? targets.depthSrv : targets.hizMipSrv[m - 1], targets.hizMipUav[m], srcW, srcH, dstW, dstH};
        cmd->SetComputeRoot32BitConstants(1, 6, c, 0);
        cmd->Dispatch((dstW + 7) / 8, (dstH + 7) / 8, 1);
        b = transitionBarrier(hiz, kUav, kNpsr, m);
        cmd->ResourceBarrier(1, &b);
        srcW = dstW;
        srcH = dstH;
    }
    b = transitionBarrier(depth, kNpsr, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    cmd->ResourceBarrier(1, &b);
}

void Renderer::Impl::recordCull0(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    timestamp(cmd, ctx, 0);
    D3D12_RESOURCE_BARRIER b[4];
    b[0] = transitionBarrier(targets.color->GetResource(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    b[1] = transitionBarrier(counters.res(), kUav, D3D12_RESOURCE_STATE_COPY_DEST);
    b[2] = transitionBarrier(dispatchArgs.res(), kIndirect, kUav);
    cmd->ResourceBarrier(3, b);

    // Sky is still Arma's, so the background is the fog colour: what far terrain fades into.
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = targets.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE motionRtv = rtv;
    motionRtv.ptr += gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const float e = ctx.fc->exposure;
    const bool gamma = (ctx.fc->flags & kFrameEncodeGamma) != 0;
    float background[4] = {0, 0, 0, 1};
    for (int i = 0; i < 3; ++i) {
        const float mapped = 1.0f - std::exp(-ctx.fc->fogColor[i] * e);
        background[i] = gamma ? std::pow(mapped, 1.0f / 2.2f) : mapped;
    }
    const float zero[4] = {0, 0, 0, 0};
    cmd->ClearRenderTargetView(rtv, background, 0, nullptr);
    cmd->ClearRenderTargetView(motionRtv, zero, 0, nullptr);
    cmd->ClearDepthStencilView(targets.dsvHeap->GetCPUDescriptorHandleForHeapStart(), D3D12_CLEAR_FLAG_DEPTH, ctx.reversed ? 0.0f : 1.0f, 0, 0, nullptr);

    // Counters start the frame at zero.
    const UploadSlice zeros = ctx.fr->ring.alloc(kCounterCount * 4);
    if (zeros.cpu) {
        std::memset(zeros.cpu, 0, kCounterCount * 4);
        cmd->CopyBufferRegion(counters.res(), 0, zeros.res, zeros.offset, kCounterCount * 4);
    }
    b[0] = transitionBarrier(counters.res(), D3D12_RESOURCE_STATE_COPY_DEST, kUav);
    cmd->ResourceBarrier(1, b);

    D3D12_RESOURCE_BARRIER uavSync = {};
    uavSync.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;   // null resource: every UAV write so far is finished
    cmd->SetPipelineState(psoCullInstances.Get());
    cmd->SetComputeRoot32BitConstant(1, 0, 0);
    cmd->Dispatch((ctx.fc->instanceCount + 63) / 64, 1, 1);
    cmd->ResourceBarrier(1, &uavSync);
    cmd->SetPipelineState(psoCullArgs.Get());
    const uint32_t a0[3] = {kCounterCandidates0, kMaxCandidates, 0};
    cmd->SetComputeRoot32BitConstants(1, 3, a0, 0);
    cmd->Dispatch(1, 1, 1);
    b[0] = transitionBarrier(dispatchArgs.res(), kUav, kIndirect);
    cmd->ResourceBarrier(1, b);
    cmd->SetPipelineState(psoCullClusters.Get());
    cmd->SetComputeRoot32BitConstant(1, 0, 0);
    cmd->ExecuteIndirect(sigDispatch.Get(), 1, dispatchArgs.res(), 0, nullptr, 0);

    b[0] = transitionBarrier(args.res(), kUav, kIndirect);
    b[1] = transitionBarrier(counters.res(), kUav, kIndirect);
    b[2] = transitionBarrier(draws.res(), kUav, kReadState);
    cmd->ResourceBarrier(3, b);
    timestamp(cmd, ctx, 1);
}

void Renderer::Impl::drawBins(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx, uint32_t pass, uint32_t firstBin, uint32_t lastBin) {
    cmd->SetGraphicsRoot32BitConstant(1, drawsSrv, 1);
    for (uint32_t bin = firstBin; bin <= lastBin; ++bin) {
        ID3D12PipelineState* pso = drawPso(ctx.reversed, static_cast<PsoKind>(bin));
        if (!pso) continue;
        cmd->SetPipelineState(pso);
        const uint32_t slot = pass * BinCount + bin;
        cmd->ExecuteIndirect(sigDraw.Get(), kMaxDraws[bin], args.res(), uint64_t(binBase[slot]) * sizeof(GpuDrawArgs),
                             counters.res(), uint64_t(kCounterDraws + slot) * 4);
    }
}

void Renderer::Impl::recordDraw0(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    bindTargets(cmd);
    drawBins(cmd, ctx, 0, BinOpaque, BinAlphaTest);
    timestamp(cmd, ctx, 2);
}

void Renderer::Impl::recordCull1(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    buildHiZ(cmd);   // from what pass 0 drew
    D3D12_RESOURCE_BARRIER b[4];
    b[0] = transitionBarrier(args.res(), kIndirect, kUav);
    b[1] = transitionBarrier(counters.res(), kIndirect, kUav);
    b[2] = transitionBarrier(draws.res(), kReadState, kUav);
    b[3] = transitionBarrier(dispatchArgs.res(), kIndirect, kUav);
    cmd->ResourceBarrier(4, b);
    D3D12_RESOURCE_BARRIER uavSync = {};
    uavSync.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;

    // Instances held back by pass 0.
    cmd->SetPipelineState(psoCullArgs.Get());
    const uint32_t a1[3] = {kCounterRetest, kMaxRetest, 1};
    cmd->SetComputeRoot32BitConstants(1, 3, a1, 0);
    cmd->Dispatch(1, 1, 1);
    b[0] = transitionBarrier(dispatchArgs.res(), kUav, kIndirect);
    cmd->ResourceBarrier(1, b);
    cmd->SetPipelineState(psoCullInstances.Get());
    cmd->SetComputeRoot32BitConstant(1, 1, 0);
    cmd->ExecuteIndirect(sigDispatch.Get(), 1, dispatchArgs.res(), sizeof(D3D12_DISPATCH_ARGUMENTS), nullptr, 0);
    cmd->ResourceBarrier(1, &uavSync);

    // Their clusters, plus the clusters pass 0 held back.
    b[0] = transitionBarrier(dispatchArgs.res(), kIndirect, kUav);
    cmd->ResourceBarrier(1, b);
    cmd->SetPipelineState(psoCullArgs.Get());
    const uint32_t a2[3] = {kCounterCandidates1, kMaxCandidates, 2};
    cmd->SetComputeRoot32BitConstants(1, 3, a2, 0);
    cmd->Dispatch(1, 1, 1);
    b[0] = transitionBarrier(dispatchArgs.res(), kUav, kIndirect);
    cmd->ResourceBarrier(1, b);
    cmd->SetPipelineState(psoCullClusters.Get());
    cmd->SetComputeRoot32BitConstant(1, 1, 0);
    cmd->ExecuteIndirect(sigDispatch.Get(), 1, dispatchArgs.res(), 2 * sizeof(D3D12_DISPATCH_ARGUMENTS), nullptr, 0);

    b[0] = transitionBarrier(args.res(), kUav, kIndirect);
    b[1] = transitionBarrier(counters.res(), kUav, kIndirect);
    b[2] = transitionBarrier(draws.res(), kUav, kReadState);
    cmd->ResourceBarrier(3, b);
    timestamp(cmd, ctx, 3);
}

void Renderer::Impl::recordDraw1(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    bindTargets(cmd);
    drawBins(cmd, ctx, 1, BinOpaque, BinAlphaTest);
    buildHiZ(cmd);   // the whole frame's depth, for the next frame's first pass
    // Glass over the finished solid world, both passes' lists.
    drawBins(cmd, ctx, 0, BinBlend, BinBlend);
    drawBins(cmd, ctx, 1, BinBlend, BinBlend);
    timestamp(cmd, ctx, 4);
}

void Renderer::Impl::recordEffects(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx, uint32_t first, uint32_t count) {
    bindTargets(cmd);
    cmd->SetGraphicsRoot32BitConstant(1, ctx.fr->effectSrv, 1);
    int bound = -1;
    for (uint32_t i = first; i < first + count; ++i) {
        const EffectDraw& e = (*ctx.effects)[i];
        const int kind = e.additive ? PsoEffectAdditive : PsoEffectAlpha;
        if (kind != bound) {
            ID3D12PipelineState* pso = drawPso(ctx.reversed, static_cast<PsoKind>(kind));
            if (!pso) continue;
            cmd->SetPipelineState(pso);
            bound = kind;
        }
        cmd->SetGraphicsRoot32BitConstant(1, i, 0);
        cmd->DrawIndexedInstanced(e.indexCount, 1, e.firstIndex, 0, 0);
    }
}

void Renderer::Impl::recordFinish(ID3D12GraphicsCommandList* cmd, const FrameCtx& ctx) {
    timestamp(cmd, ctx, 5);
    D3D12_RESOURCE_BARRIER b[4];
    if (ctx.smaa) {
        // Anti-aliasing reads the finished image and writes its own output, which the shell then copies.
        b[0] = transitionBarrier(targets.color->GetResource(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmd->ResourceBarrier(1, b);
        smaa.record(cmd, gpu, ctx.fr->ring, colorSrv);
    }
    b[0] = transitionBarrier(targets.color->GetResource(),
                             ctx.smaa ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
    b[1] = transitionBarrier(counters.res(), kIndirect, D3D12_RESOURCE_STATE_COPY_SOURCE);
    b[2] = transitionBarrier(args.res(), kIndirect, kUav);
    b[3] = transitionBarrier(draws.res(), kReadState, kUav);
    cmd->ResourceBarrier(4, b);
    cmd->CopyBufferRegion(ctx.fr->counterReadback.res(), 0, counters.res(), 0, kCounterCount * 4);
    b[0] = transitionBarrier(counters.res(), D3D12_RESOURCE_STATE_COPY_SOURCE, kUav);
    cmd->ResourceBarrier(1, b);
    timestamp(cmd, ctx, 6);
    cmd->ResolveQueryData(timerHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ctx.timerBase, 7, ctx.fr->timerReadback.res(), 0);
}

// -------------------------------------------------------------------------------------------------
// The frame

void Renderer::Impl::renderFrame(const FrameSnapshot& frame) {
    std::lock_guard<std::mutex> frameLock(frameMutex);
    if (failed || !gpu.device) return;
    const double cpuStart = shell::nowMs();

    // With nothing to go on, nothing is drawn and Arma's image stays.
    const char* off = nullptr;
    const interop::TargetInfo info = interop::targetInfo();
    if (!safety::active() || !settings().enabled || settings().probeOnly) off = "renderer is off";
    else if (shaderTable().size() == 0) off = "shader table is empty";
    else if (mapDb().size() == 0) off = "map database is empty";
    else if (info.width == 0 || info.height == 0) off = "no shared target yet";
    if (off) {
        notHandled(frame, off);
        return;
    }
    if (!ensureTargets(info)) {
        fail("render targets could not be created");
        return;
    }

    Camera cam;
    SpaceInfo space;
    const char* reason = nullptr;
    bool draw = true;
    if (!frame.camera.valid) { reason = "camera not found in Arma's buffers yet"; draw = false; }
    else if (!rendererHandles(frame)) { reason = "this view is not handled by the new renderer"; draw = false; }
    else if (!computeCamera(frame, cam, space)) {
        reason = "Arma's projection is not a perspective projection we understand";
        draw = false;
        if (!warnedProjection) {
            warnedProjection = true;
            RTG_LOGW("render", "%s", reason);
        }
    }

    // Frame resources go round; wait for the GPU to be done with this set.
    FrameRes& fr = frames[serial % kFrameCount];
    if (!waitForSerial(fr.serial, kFrameWaitMs)) {
        notHandled(frame, "waiting for the GPU (Arma is not drawing)");
        return;
    }
    gpu.collect(frameFence->GetCompletedValue());
    readBack(fr);
    gpu.setFrameSerial(serial + 1);
    fr.ring.reset();
    for (auto& a : fr.alloc) a->Reset();

    // Loading and the map database go on even when this frame cannot be drawn.
    scene.update(fr.ring);

    FrameConstants fc = {};
    std::vector<EffectDraw> effects;
    LightingSources lightSources;
    moving.clear();
    const uint32_t staticCount = (draw && space.axesValid) ? scene.staticInstanceCount() : 0;
    // Cut-over with only some pass kinds stopped: Arma's remaining 3D draws go on top of our image.
    InjectPlan plan;
    if (draw && settings().cutOver && cutover::enabled()) {
        uint32_t remaining = 0;
        bool anyStopped = false;
        for (PassKind k : {PassKind::Opaque, PassKind::Terrain, PassKind::Vegetation, PassKind::Water, PassKind::Sky,
                           PassKind::Clouds, PassKind::Transparent, PassKind::Particles}) {
            if (cutover::passBlocked(k)) anyStopped = true;
            else remaining |= 1u << static_cast<uint32_t>(k);
        }
        if (anyStopped) plan = makeInjectPlan(frame, remaining);
    }
    if (draw) {
        buildMovingFrame(frame, scene, space, moving, plan);
        tracker.match(moving, space);
        if (space.axesValid) scene.appendLand(moving);

        // Moving instances, their last-frame transforms and bones go straight into upload memory, on all cores.
        const uint32_t n = static_cast<uint32_t>(moving.items.size());
        const uint32_t boneTotal = static_cast<uint32_t>(moving.bones.size() + moving.prevBones.size());
        const UploadSlice instSlice = fr.ring.alloc(uint64_t(std::max(n, 1u)) * sizeof(GpuInstance), sizeof(GpuInstance));
        const UploadSlice dynSlice = fr.ring.alloc(uint64_t(std::max(n, 1u)) * sizeof(GpuDynamic), sizeof(GpuDynamic));
        const UploadSlice boneSlice = fr.ring.alloc(uint64_t(std::max(boneTotal, 1u)) * sizeof(Mat34), sizeof(Mat34));
        if (!instSlice.cpu || !dynSlice.cpu || !boneSlice.cpu) {
            fail("out of upload memory");
            return;
        }
        const uint32_t prevBoneBase = static_cast<uint32_t>(moving.bones.size());
        if (!moving.bones.empty()) std::memcpy(boneSlice.cpu, moving.bones.data(), moving.bones.size() * sizeof(Mat34));
        if (!moving.prevBones.empty()) {
            std::memcpy(boneSlice.cpu + moving.bones.size() * sizeof(Mat34), moving.prevBones.data(), moving.prevBones.size() * sizeof(Mat34));
        }
        GpuInstance* gi = reinterpret_cast<GpuInstance*>(instSlice.cpu);
        GpuDynamic* gd = reinterpret_cast<GpuDynamic*>(dynSlice.cpu);
        const std::vector<MovingItem>& items = moving.items;
        jobs::parallelFor(n, 1024, [&](uint32_t begin, uint32_t end) {
            ScopedThreadTime timed;
            for (uint32_t i = begin; i < end; ++i) {
                const MovingItem& item = items[i];
                std::memcpy(gi[i].world, item.world.m, sizeof(gi[i].world));
                gi[i].model = item.model;
                gi[i].material = item.material;
                // Effects are drawn in Arma's order by recordEffects, so the culling pass must skip them.
                // Skinned bounds are in the bind pose, so skinned instances are not culled by bounds.
                gi[i].flags = item.flags | (item.effect ? kInstHidden : 0u) | (item.boneCount ? kInstNoCull : 0u);
                gi[i].dyn = i;
                std::memcpy(gd[i].prevWorld, item.hasPrev ? item.prevWorld.m : item.world.m, sizeof(gd[i].prevWorld));
                gd[i].boneOffset = item.boneFirst;
                gd[i].prevBoneOffset = prevBoneBase + item.prevBoneFirst;
                gd[i].boneCount = item.boneCount;
                gd[i].pad = 0;
            }
        });
        gpu.structuredSrv(fr.movingSrv, instSlice.res, instSlice.offset / sizeof(GpuInstance), std::max(n, 1u), sizeof(GpuInstance));
        gpu.structuredSrv(fr.dynamicsSrv, dynSlice.res, dynSlice.offset / sizeof(GpuDynamic), std::max(n, 1u), sizeof(GpuDynamic));
        gpu.structuredSrv(fr.bonesSrv, boneSlice.res, boneSlice.offset / sizeof(Mat34), std::max(boneTotal, 1u), sizeof(Mat34));

        // Effect draws keep Arma's order and are issued one by one.
        std::vector<GpuDraw> effectRecords;
        for (uint32_t i = 0; i < n; ++i) {
            if (!items[i].effect) continue;
            EffectDraw e = {i, 0, 0, items[i].additive};
            uint32_t firstCluster = 0;
            float sphere[4];
            if (!scene.wholeMesh(items[i].model, e.firstIndex, e.indexCount, firstCluster, sphere)) continue;
            effects.push_back(e);
            effectRecords.push_back({staticCount + i, firstCluster});
        }
        const UploadSlice effectSlice = fr.ring.alloc(std::max<size_t>(effectRecords.size(), 1) * sizeof(GpuDraw), sizeof(GpuDraw));
        if (!effectSlice.cpu) {
            fail("out of upload memory");
            return;
        }
        if (!effectRecords.empty()) std::memcpy(effectSlice.cpu, effectRecords.data(), effectRecords.size() * sizeof(GpuDraw));
        gpu.structuredSrv(fr.effectSrv, effectSlice.res, effectSlice.offset / sizeof(GpuDraw),
                          static_cast<uint32_t>(std::max<size_t>(effectRecords.size(), 1)), sizeof(GpuDraw));

        // Frame constants.
        std::memcpy(fc.viewProj, cam.viewProj, sizeof(fc.viewProj));
        if (!havePrev) {
            std::memcpy(prevViewProj, cam.viewProj, sizeof(prevViewProj));
            std::memcpy(prevStaticOffset, space.staticOffset, sizeof(prevStaticOffset));
        }
        std::memcpy(fc.prevViewProj, prevViewProj, sizeof(fc.prevViewProj));
        // Frustum planes from the combined matrix (row vectors: clip.x = dot(v, column 0), and so on).
        const float* m = cam.viewProj;
        const auto column = [&](int c, float out[4]) { for (int r = 0; r < 4; ++r) out[r] = m[r * 4 + c]; };
        float cx[4], cy[4], cz[4], cw[4];
        column(0, cx); column(1, cy); column(2, cz); column(3, cw);
        for (int i = 0; i < 4; ++i) {
            fc.frustum[0][i] = cw[i] + cx[i];
            fc.frustum[1][i] = cw[i] - cx[i];
            fc.frustum[2][i] = cw[i] + cy[i];
            fc.frustum[3][i] = cw[i] - cy[i];
            fc.frustum[4][i] = cz[i];            // depth >= 0
            fc.frustum[5][i] = cw[i] - cz[i];    // depth <= 1
        }
        for (auto& plane : fc.frustum) {
            const float len = std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
            if (len > 1e-6f) {
                for (float& v : plane) v /= len;
            } else {
                // A plane at infinity (far plane of an infinite projection): always passes.
                plane[0] = plane[1] = plane[2] = 0;
                plane[3] = 1;
            }
        }
        for (int i = 0; i < 3; ++i) {
            fc.staticOffset[i] = static_cast<float>(space.staticOffset[i]);
            fc.prevStaticOffset[i] = static_cast<float>(prevStaticOffset[i]);
            fc.cameraPos[i] = cam.position[i];
        }
        fc.viewport[0] = static_cast<float>(targets.width);
        fc.viewport[1] = static_cast<float>(targets.height);
        fc.invViewport[0] = 1.0f / fc.viewport[0];
        fc.invViewport[1] = 1.0f / fc.viewport[1];
        fc.hizSize[0] = static_cast<float>(targets.hizWidth);
        fc.hizSize[1] = static_cast<float>(targets.hizHeight);
        fc.hizMips = targets.hizMips;
        fc.flags = (cam.reversedZ ? kFrameReversedZ : 0u) | ((targets.hizValid && havePrev) ? kFramePrevHiZValid : 0u) |
                   (isSrgb(targets.format) ? 0u : kFrameEncodeGamma);
        fc.projScale = cam.projScale;
        // Detail level limits by quality: allowed error in pixels for generated levels, and the size
        // on screen under which Arma's own levels start to step down.
        const int q = settings().quality;
        fc.lodErrorPixels = q >= 2 ? 0.75f : q == 1 ? 1.25f : 2.5f;
        fc.lodBasePixels = q >= 2 ? 160.0f : q == 1 ? 240.0f : 360.0f;
        // Seconds within the minute: enough for the wind, and small enough to stay exact as a float.
        fc.time = static_cast<float>(std::fmod(shell::nowMs() * 0.001, 60.0));
        fc.prevTime = havePrev ? prevTime : fc.time;
        fc.instanceCount = staticCount + n;
        fc.staticInstanceCount = staticCount;
        fc.maxCandidates = kMaxCandidates;
        fc.maxRetest = kMaxRetest;
        for (uint32_t b = 0; b < BinCount; ++b) fc.maxDraws[b] = kMaxDraws[b];
        std::memcpy(fc.binBase, binBase, sizeof(fc.binBase));
        fc.movingInstancesSrv = fr.movingSrv;
        fc.dynamicsSrv = fr.dynamicsSrv;
        fc.bonesSrv = fr.bonesSrv;
        fc.drawsSrv = drawsSrv;
        fc.drawsUav = drawsUav;
        fc.argsUav = argsUav;
        fc.countersUav = countersUav;
        fc.candidates0Uav = candidates0Uav;
        fc.candidates1Uav = candidates1Uav;
        fc.retestUav = retestUav;
        fc.dispatchArgsUav = dispatchArgsUav;
        fc.hizSrv = targets.hizSrv;
        fc.depthSrv = targets.depthSrv;
        fc.effectDrawsSrv = fr.effectSrv;
        lightSources = fillLighting(frame, fc);
    }

    const UploadSlice constSlice = fr.ring.alloc(sizeof(FrameConstants), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    if (!constSlice.cpu) {
        fail("out of upload memory");
        return;
    }
    FrameCtx ctx;
    ctx.fr = &fr;
    ctx.constants = constSlice.res->GetGPUVirtualAddress() + constSlice.offset;
    ctx.fc = &fc;
    ctx.reversed = cam.reversedZ;
    // Only for an image that replaces Arma's whole frame. An image that goes under Arma's remaining
    // passes has empty (background) pixels where Arma still draws; smoothing against those leaves halos.
    ctx.smaa = draw && !plan.active && smaaAvailable && fxLevel(Fx::Smaa) > 0 &&
               smaa.resize(gpu, targets.width, targets.height, targets.format);
    ctx.timerBase = static_cast<uint32_t>(serial % kFrameCount) * kTimersPerFrame;
    ctx.effects = &effects;
    ctx.staticCount = staticCount;

    // First list on this thread: the scene's queued copies must be recorded before the table
    // indices are known (a table that grew has a new view).
    const auto reset = [&](uint32_t index) { return SUCCEEDED(lists[index]->Reset(fr.alloc[index].Get(), nullptr)); };
    if (!reset(kListCull0)) {
        fail("command list could not be reset");
        return;
    }
    beginList(lists[kListCull0].Get(), ctx);
    if (!scene.flush(lists[kListCull0].Get())) {
        lists[kListCull0]->Close();
        fail("scene tables could not grow");
        return;
    }
    scene.fillTableIndices(fc);
    std::memcpy(constSlice.cpu, &fc, sizeof(fc));

    ID3D12CommandList* submit[kMaxLists];
    uint32_t submitCount = 0;
    bool recordOk = true;
    uint32_t effectLists = 0;
    if (draw) {
        // Make the pipelines here, not inside the jobs: creation is slow the first time and not worth racing.
        for (int k = 0; k < PsoCount; ++k) recordOk = drawPso(cam.reversedZ, static_cast<PsoKind>(k)) != nullptr && recordOk;
        const uint32_t effectCount = static_cast<uint32_t>(effects.size());
        effectLists = effectCount == 0 ? 0 : std::min(kMaxEffectLists, (effectCount + 255) / 256);
        for (uint32_t i = kListDraw0; i < kListEffects + effectLists; ++i) recordOk = reset(i) && recordOk;
        if (recordOk) {
            // The other lists are recorded on job workers while this thread records the first.
            std::atomic<bool> closed{true};
            jobs::Counter* done = jobs::newCounter();
            const auto record = [&](uint32_t index, auto&& fn) {
                jobs::run([this, index, &ctx, &closed, fn] {
                    ScopedThreadTime timed;
                    ID3D12GraphicsCommandList* cmd = lists[index].Get();
                    beginList(cmd, ctx);
                    fn(cmd);
                    if (FAILED(cmd->Close())) closed = false;
                }, done, jobs::Priority::High);
            };
            record(kListDraw0, [this, &ctx](ID3D12GraphicsCommandList* cmd) { recordDraw0(cmd, ctx); });
            record(kListCull1, [this, &ctx](ID3D12GraphicsCommandList* cmd) { recordCull1(cmd, ctx); });
            record(kListDraw1, [this, &ctx](ID3D12GraphicsCommandList* cmd) { recordDraw1(cmd, ctx); });
            record(kListFinish, [this, &ctx](ID3D12GraphicsCommandList* cmd) { recordFinish(cmd, ctx); });
            for (uint32_t e = 0; e < effectLists; ++e) {
                const uint32_t first = e * effectCount / effectLists, last = (e + 1) * effectCount / effectLists;
                record(kListEffects + e, [this, &ctx, first, last](ID3D12GraphicsCommandList* cmd) { recordEffects(cmd, ctx, first, last - first); });
            }
            {
                ScopedThreadTime timed;
                recordCull0(lists[kListCull0].Get(), ctx);
            }
            jobs::wait(done);
            jobs::freeCounter(done);
            recordOk = closed;
        }
    }
    recordOk = SUCCEEDED(lists[kListCull0]->Close()) && recordOk;
    if (!recordOk) {
        fail("command lists could not be recorded");
        return;
    }
    submit[submitCount++] = lists[kListCull0].Get();
    if (draw) {
        submit[submitCount++] = lists[kListDraw0].Get();
        submit[submitCount++] = lists[kListCull1].Get();
        submit[submitCount++] = lists[kListDraw1].Get();
        for (uint32_t e = 0; e < effectLists; ++e) submit[submitCount++] = lists[kListEffects + e].Get();
        submit[submitCount++] = lists[kListFinish].Get();
        // The shell may still be copying last frame's image out of the colour target.
        if (targets.colorBusyUntil) queue->Wait(interop::copyDoneFence(), targets.colorBusyUntil);
    }
    queue->ExecuteCommandLists(submitCount, submit);
    ++serial;
    queue->Signal(frameFence.Get(), serial);
    fr.serial = serial;
    fr.hasReadback = draw;
    fr.instanceTotal = fc.instanceCount;
    if (FAILED(gpu.device->GetDeviceRemovedReason())) {
        fail("the Direct3D 12 device was removed");
        return;
    }

    // Is this image a full replacement for Arma's? If anything is missing, Arma's image stays
    // (unless partial images were asked for while developing).
    const SceneCounts counts = scene.counts();
    if (draw && !reason) {
        if (!space.axesValid) reason = "Arma's render space is not understood: map objects cannot be placed";
        else if (!counts.staticComplete) reason = "map objects are still loading or some models are not in the asset cache";
        else if (!scene.staticTransformsTrusted()) reason = "map object transforms disagree with Arma's own draws";
        else if (moving.notUnderstood) reason = "some of Arma's world draws are not explained by the shader table";
        else if (moving.keptByArma) reason = "sky, water or effects are still drawn by Arma";
        else if (moving.loading || counts.meshesLoading || counts.texturesLoading) reason = "geometry or textures are still loading";
    }
    // 'reason' covers everything the new image must hold itself. What Arma draws after the injection
    // point is not a gap, but such an image may only go in at that point, never over Arma's finished one.
    const bool injectable = draw && reason == nullptr && plan.active && plan.firstDraw != UINT32_MAX;
    if (draw && !reason && moving.drawnOnTopByArma) reason = "Arma draws its remaining passes on top of it";
    const bool complete = draw && reason == nullptr;
    const bool handled = complete || (draw && allowPartial);
    if (draw) {
        targets.hizValid = true;
        interop::SceneSubmit s;
        ID3D12Resource* const image = (ctx.smaa && smaa.wroteOutput()) ? smaa.output() : targets.color->GetResource();
        s.color = (handled || injectable) ? image : nullptr;
        s.depth = injectable ? targets.depth->GetResource() : nullptr;   // rests in DEPTH_WRITE
        s.srcDone = frameFence.Get();
        s.srcDoneValue = serial;
        s.frame = frame.frameNumber;
        s.showBeforeUi = handled;
        s.showAtInjection = injectable;
        s.reversedZ = cam.reversedZ;
        s.armaReversedZ = cam.armaReversedZ;
        s.depthToArmaScale = cam.toArmaScale;
        s.depthToArmaBias = cam.toArmaBias;
        const uint64_t busy = interop::submitScene(s);
        if (busy) targets.colorBusyUntil = busy;
        std::memcpy(prevViewProj, cam.viewProj, sizeof(prevViewProj));
        std::memcpy(prevStaticOffset, space.staticOffset, sizeof(prevStaticOffset));
        prevTime = fc.time;
        havePrev = true;
    } else {
        interop::submitSceneCopy(nullptr, nullptr, 0, frame.frameNumber, false);
        havePrev = false;
        targets.hizValid = false;
        tracker.reset();
    }

    std::lock_guard<std::mutex> lock(statsMutex);
    DetailedStats& d = detailed;
    d.frame = frame.frameNumber;
    d.imageComplete = complete;
    d.reason = reason ? reason : "";
    d.cpuFrameMs = shell::nowMs() - cpuStart;
    d.threadCount = takeThreadTimes(d.threadMs, 32);
    d.instances = fc.instanceCount;
    d.movingItems = static_cast<uint32_t>(moving.items.size());
    d.effectDraws = static_cast<uint32_t>(effects.size());
    d.worldDraws = moving.worldDraws;
    d.coveredByStatic = moving.coveredByStatic;
    d.loading = moving.loading;
    d.notUnderstood = moving.notUnderstood;
    d.keptByArma = moving.keptByArma;
    d.drawnOnTopByArma = moving.drawnOnTopByArma;
    d.injectable = injectable;
    d.staticObjects = counts.staticObjects;
    d.staticModelsUsed = counts.staticModelsUsed;
    d.staticModelsReady = counts.staticModelsReady;
    d.meshesLoading = counts.meshesLoading;
    d.texturesLoading = counts.texturesLoading;
    d.meshesFailed = counts.meshesFailed;
    d.unknownMaterials = counts.unknownMaterials;
    d.geometryBytes = counts.geometryBytes;
    d.textureBytes = counts.textureBytes;
    d.lightFromArma[0] = lightSources.sunColor;
    d.lightFromArma[1] = lightSources.ambient;
    d.lightFromArma[2] = lightSources.ambientGround;
    d.lightFromArma[3] = lightSources.fogColor;
    d.lightFromArma[4] = lightSources.exposure;
    stats.cpuMs = d.cpuFrameMs;
    stats.unknownMaterials = counts.unknownMaterials;
}

void Renderer::Impl::threadMain() {
    SetThreadDescription(GetCurrentThread(), L"rtg render");
    hook::setThreadInternal(true);   // nothing this thread does is one of Arma's D3D11 calls
    uint64_t lastFrame = ~0ull;
    double lastReport = shell::nowMs();
    while (!stop) {
        std::shared_ptr<const FrameSnapshot> snapshot = frameExchange().latest();
        if (snapshot && snapshot->frameNumber != lastFrame) {
            lastFrame = snapshot->frameNumber;
            try {
                renderFrame(*snapshot);
            } catch (const std::exception& e) {
                fail(e.what());
            } catch (...) {
                fail("the render thread failed");
            }
        } else {
            WaitForSingleObject(wakeEvent, 2);
        }
        try {
            imagediff::service();
        } catch (...) {
            RTG_LOGE("render", "image-difference tool failed");
        }
        // One line every few seconds for the tests in docs/TESTING_B.md (written here, never on Arma's thread).
        const double now = shell::nowMs();
        if (now - lastReport >= 5000.0 && lastFrame != ~0ull) {
            lastReport = now;
            logReport();
        }
    }
}

void Renderer::Impl::logReport() {
    DetailedStats d;
    {
        std::lock_guard<std::mutex> lock(statsMutex);
        d = detailed;
    }
    const interop::ShellStats shellStats = interop::shellStats();
    double gpu = 0, workers = 0, busiest = 0;
    for (double ms : d.gpuStageMs) gpu += ms;
    for (uint32_t i = 0; i < d.threadCount; ++i) {
        workers += d.threadMs[i];
        busiest = std::max(busiest, d.threadMs[i]);
    }
    RTG_LOGI("render", "frame %llu: %s%s | GPU %.2f ms (cull %.2f, draw %.2f, pyramid+cull %.2f, draw %.2f, effects %.2f, finish %.2f) | "
                       "CPU frame %.2f ms, %u threads, %.2f ms in total, busiest %.2f ms",
             static_cast<unsigned long long>(d.frame), d.imageComplete ? "complete" : (d.injectable ? "for injection: " : "not shown: "), d.imageComplete ? "" : d.reason, gpu,
             d.gpuStageMs[0], d.gpuStageMs[1], d.gpuStageMs[2], d.gpuStageMs[3], d.gpuStageMs[4], d.gpuStageMs[5], d.cpuFrameMs,
             d.threadCount, workers, busiest);
    RTG_LOGI("render", "  instances %u (visible %u), clusters drawn %u, dropped %u | Arma world draws %u: moving %u, map objects %u, loading %u, "
                       "not understood %u, kept by Arma %u | map objects %u, models %u of %u ready, unknown materials %u",
             d.instances, d.instancesVisible, d.clustersDrawn, d.drawsDropped, d.worldDraws, d.movingItems, d.coveredByStatic, d.loading,
             d.notUnderstood, d.keptByArma, d.staticObjects, d.staticModelsReady, d.staticModelsUsed, d.unknownMaterials);
    RTG_LOGI("shell", "  compose on Arma's thread: CPU %.3f ms average, %.3f ms worst | GPU %.3f ms average, %.3f ms worst | "
                      "new image shown %llu frames, Arma's kept %llu",
             shellStats.cpuMsAvg, shellStats.cpuMsMax, shellStats.gpuMsAvg, shellStats.gpuMsMax,
             static_cast<unsigned long long>(shellStats.composed), static_cast<unsigned long long>(shellStats.kept));
}

// -------------------------------------------------------------------------------------------------
// Public interface

bool Renderer::init(ID3D12Device* device) {
    if (impl_) return true;
    Impl* impl = new Impl();
    bool ok = false;
    try {
        ok = impl->init(device);
    } catch (...) {
        ok = false;
    }
    if (!ok) {
        try {
            impl->shutdown();
        } catch (...) {
        }
        delete impl;
        safety::trip(safety::OffReason::D3D12Unavailable, "the new renderer could not start (see the log)");
        return false;
    }
    impl_ = impl;
    RTG_LOGI("render", "renderer started; %u job workers", jobs::workerCount());
    return true;
}

void Renderer::shutdown() {
    if (!impl_) return;
    try {
        impl_->shutdown();
    } catch (...) {
    }
    delete impl_;
    impl_ = nullptr;
}

void Renderer::resize(const RenderTargetInfo&) {
    // Targets follow the shell's shared textures (interop::targetInfo) at the start of each frame;
    // all there is to do here is not to wait for the next snapshot.
    wake();
}

void Renderer::renderFrame(const FrameSnapshot& frame) {
    if (!impl_) return;
    try {
        impl_->renderFrame(frame);
    } catch (...) {
        impl_->fail("the frame could not be rendered");
    }
}

Renderer::Stats Renderer::lastStats() const {
    if (!impl_) return Stats();
    std::lock_guard<std::mutex> lock(impl_->statsMutex);
    return impl_->stats;
}

Renderer::DetailedStats Renderer::detailedStats() const {
    if (!impl_) return DetailedStats();
    std::lock_guard<std::mutex> lock(impl_->statsMutex);
    return impl_->detailed;
}

void Renderer::wake() {
    if (impl_ && impl_->wakeEvent) SetEvent(impl_->wakeEvent);
}

void Renderer::setAllowPartialImage(bool allow) {
    if (impl_) impl_->allowPartial = allow;
}

Renderer& renderer() {
    static Renderer instance;
    return instance;
}

}  // namespace rtg
