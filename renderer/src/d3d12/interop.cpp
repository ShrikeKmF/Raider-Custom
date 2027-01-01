// Package 3: the shell. A D3D12 device beside Arma's D3D11 device on the same adapter, two shared
// colour textures (written by D3D12, read by D3D11), a shared copy of Arma's own 3D image, shared
// fences in both directions, and the copy that puts the new image under Arma's interface.
//
// Arma keeps its swap chain. Nothing here blocks Arma's thread on the GPU: waits are queued on the
// GPU (ID3D11DeviceContext4::Wait, ID3D12CommandQueue::Wait).
#include "d3d12/interop.h"
#include "d3d12/image_diff.h"
#include "d3d12/shell_internal.h"
#include "d3d12/shell_util.h"
#include "capture/frame_data.h"
#include "core/config.h"
#include "core/log.h"
#include "cutover/policy.h"
#include "hook/hooks.h"
#include "hook/registry.h"
#include "safety/safety.h"
#include "viewmodes/view_state.h"

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <atomic>
#include <deque>
#include <exception>
#include <mutex>
#include <string>

using Microsoft::WRL::ComPtr;

namespace rtg::interop {
namespace {

// Frame numbers here are the frame Arma is recording; the newest image can only come from the frame
// before it, so a fresh image has age 1. Older than this means the renderer stalled.
constexpr uint64_t kMaxImageAgeFrames = 4;
constexpr int kTimerSets = 4;
constexpr int kCopyAllocators = 4;

struct SharedTexture {
    ComPtr<ID3D12Resource> tex12;
    ComPtr<ID3D11Texture2D> tex11;
};

// One measurement of the shell's GPU cost on the D3D11 side.
struct TimerSet {
    ComPtr<ID3D11Query> disjoint, begin, end;
    bool pending = false;
};

struct State {
    ComPtr<ID3D11Device> dev11;
    ComPtr<ID3D11Device1> dev11_1;
    ComPtr<ID3D11Device5> dev11_5;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> dev12;
    ComPtr<ID3D12CommandQueue> queue;        // the renderer's queue
    ComPtr<ID3D12CommandQueue> shellQueue;   // scene copies and image difference

    // 'rendered': D3D12 signals when a finished image is in a shared texture; D3D11 waits on it.
    // 'composed': D3D11 signals when it has finished reading; D3D12 waits before overwriting.
    ComPtr<ID3D12Fence> rendered12, composed12, copyDone;
    ComPtr<ID3D11Fence> rendered11, composed11;
    HANDLE copyDoneEvent = nullptr;

    ComPtr<ID3D12CommandAllocator> copyAlloc[kCopyAllocators];
    uint64_t copyAllocBusyUntil[kCopyAllocators] = {};
    ComPtr<ID3D12GraphicsCommandList> copyList;
    uint32_t copyAllocNext = 0;
    std::mutex submitMutex;                  // shell queue submissions
    std::atomic<uint64_t> copyDoneValue{0};  // last value signalled on copyDone (written under submitMutex)

    std::mutex lock;                         // everything below
    SharedTexture scene[2];
    SharedTexture depth[2];                  // R32_FLOAT copies of the renderer's depth, paired with scene[]
    SharedTexture arma;
    TargetInfo info;
    int published = -1;                      // index of the scene texture holding the newest image
    uint64_t publishedFrame = 0;
    uint64_t publishedValue = 0;             // 'rendered' fence value for that image
    bool publishedHandled = false;           // may replace Arma's finished image before the interface
    bool publishedInject = false;            // may go under Arma's remaining passes at the injection point
    bool publishedReversedZ = false, publishedArmaReversedZ = false;
    float publishedDepthScale = 1.0f, publishedDepthBias = 0.0f;
    uint64_t injectedFrame = 0;              // Arma frame whose targets already hold the new image
    uint64_t renderedValue = 0;              // last value signalled on 'rendered'
    uint64_t composeIssued = 0;              // last value D3D11 has queued on 'composed'
    uint64_t busyUntil[2] = {};              // 'composed' value after which D3D11 is done reading scene[i]
    bool armaLocked = false;                 // image difference is reading the copy of Arma's image
    bool armaCapture = true;
    std::deque<std::pair<uint64_t, ComPtr<IUnknown>>> retired;

    TimerSet timers[kTimerSets];
    uint32_t timerNext = 0;
    ShellStats stats;
    bool keyWasDown = false, f9WasDown = false, f10WasDown = false;
    bool warnedDeferred = false, warnedTarget = false;

    Caps caps;
    std::atomic<bool> ready{false};
    std::atomic<HWND> outputWindow{nullptr};   // Arma's window, for the foreground test only
};

State* g = nullptr;
thread_local bool t_insideShell = false;

bool failed(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return false;
    RTG_LOGE("shell", "%s failed: 0x%08lX", what, static_cast<unsigned long>(hr));
    return true;
}

// Typeless back buffers get a concrete format for our textures; CopyResource accepts any two
// formats of the same family.
DXGI_FORMAT concreteFormat(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        default: return f;
    }
}

int formatFamily(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return 1;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return 2;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return 3;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: return 4;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_UNORM: return 5;
        case DXGI_FORMAT_R11G11B10_FLOAT: return 6;
        default: return 0;   // not a format we share
    }
}

// Tries our own D3D12Core.dll through a device factory (see agility_exports.cpp for why the
// exports alone are not enough inside Arma's process).
ComPtr<ID3D12Device> createWithOwnSdk(IDXGIAdapter1* adapter) {
    ComPtr<ID3D12Device> device;
    const std::wstring folder = shell::dllFolder() + L"D3D12\\";
    if (GetFileAttributesW((folder + L"D3D12Core.dll").c_str()) == INVALID_FILE_ATTRIBUTES) {
        RTG_LOGI("shell", "no D3D12\\D3D12Core.dll next to the DLL; using the Windows D3D12 runtime");
        return device;
    }
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    if (!d3d12) return device;
    const auto getInterface = reinterpret_cast<PFN_D3D12_GET_INTERFACE>(
        reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12GetInterface")));
    if (!getInterface) return device;   // system d3d12.dll older than build 20348
    ComPtr<ID3D12SDKConfiguration1> config;
    if (FAILED(getInterface(CLSID_D3D12SDKConfiguration, IID_PPV_ARGS(&config)))) {
        RTG_LOGI("shell", "this Windows has no D3D12 device factory; using the Windows D3D12 runtime");
        return device;
    }
    char path[1024];
    if (WideCharToMultiByte(CP_ACP, 0, folder.c_str(), -1, path, sizeof(path), nullptr, nullptr) <= 0) return device;
    ComPtr<ID3D12DeviceFactory> factory;
    HRESULT hr = config->CreateDeviceFactory(D3D12_SDK_VERSION, path, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        RTG_LOGI("shell", "device factory for SDK %u refused (0x%08lX); using the Windows D3D12 runtime",
                 static_cast<unsigned>(D3D12_SDK_VERSION), static_cast<unsigned long>(hr));
        return device;
    }
    hr = factory->CreateDevice(adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
    if (FAILED(hr)) {
        RTG_LOGW("shell", "device from our D3D12Core.dll failed (0x%08lX); using the Windows D3D12 runtime",
                 static_cast<unsigned long>(hr));
        device.Reset();
    }
    return device;
}

// Feature level 12_0, shader model 6.6 and resource binding tier 3 are what the renderer is
// written against. ExecuteIndirect is part of every D3D12 device, so it has no check of its own.
bool checkFeatures(ID3D12Device* device, Caps& caps) {
    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1};
    D3D12_FEATURE_DATA_FEATURE_LEVELS fl = {};
    fl.NumFeatureLevels = 2;
    fl.pFeatureLevelsRequested = levels;
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &fl, sizeof(fl))) ||
        fl.MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_0) {
        safety::trip(safety::OffReason::FeatureLevel, "graphics card does not support Direct3D feature level 12_0");
        return false;
    }
    // The runtime lowers HighestShaderModel to what it knows; ask from 6.6 down so an old runtime
    // that rejects a newer enum value still answers.
    D3D12_FEATURE_DATA_SHADER_MODEL sm = {D3D_SHADER_MODEL_6_6};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))) ||
        sm.HighestShaderModel < D3D_SHADER_MODEL_6_6) {
        safety::trip(safety::OffReason::FeatureLevel,
                     "shader model 6.6 not available (needs Windows 11, or a current Windows 10 and graphics driver)");
        return false;
    }
    caps.shaderModel = static_cast<int>(sm.HighestShaderModel);
    D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) ||
        options.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
        safety::trip(safety::OffReason::FeatureLevel, "resource binding tier 3 not available");
        return false;
    }
    caps.bindingTier = static_cast<int>(options.ResourceBindingTier);
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
    caps.meshShaders = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) &&
                       options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;
    return true;
}

bool makeSharedFence(ComPtr<ID3D12Fence>& fence12, ComPtr<ID3D11Fence>& fence11, const char* name) {
    if (failed(g->dev12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&fence12)), name)) return false;
    HANDLE handle = nullptr;
    if (failed(g->dev12->CreateSharedHandle(fence12.Get(), nullptr, GENERIC_ALL, nullptr, &handle), "CreateSharedHandle(fence)")) return false;
    const HRESULT hr = g->dev11_5->OpenSharedFence(handle, IID_PPV_ARGS(&fence11));
    CloseHandle(handle);
    return !failed(hr, "OpenSharedFence");
}

bool makeSharedTexture(SharedTexture& out, uint32_t width, uint32_t height, DXGI_FORMAT format, const wchar_t* name) {
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    // Simultaneous access: both devices use the texture without state hand-over; the fences order the work.
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    if (failed(g->dev12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON,
                                                 nullptr, IID_PPV_ARGS(&out.tex12)), "CreateCommittedResource(shared)")) return false;
    out.tex12->SetName(name);
    HANDLE handle = nullptr;
    if (failed(g->dev12->CreateSharedHandle(out.tex12.Get(), nullptr, GENERIC_ALL, nullptr, &handle), "CreateSharedHandle(texture)")) return false;
    const HRESULT hr = g->dev11_1->OpenSharedResource1(handle, IID_PPV_ARGS(&out.tex11));
    CloseHandle(handle);
    return !failed(hr, "OpenSharedResource1");
}

void retireLocked(ComPtr<IUnknown> object, uint64_t value) {
    if (object) g->retired.emplace_back(value, std::move(object));
}

// Frees retired objects once the shell queue has passed the value they were retired at.
void collectRetiredLocked() {
    const uint64_t done = g->copyDone->GetCompletedValue();
    while (!g->retired.empty() && g->retired.front().first <= done) g->retired.pop_front();
}

// Caller holds g->lock.
bool resizeLocked(uint32_t width, uint32_t height, DXGI_FORMAT format) {
    const DXGI_FORMAT concrete = concreteFormat(format);
    if (width == 0 || height == 0 || formatFamily(concrete) == 0) {
        RTG_LOGW("shell", "back buffer %ux%u format %u cannot be shared; original image stays", width, height,
                 static_cast<unsigned>(format));
        return false;
    }
    // Lock order everywhere is submitMutex -> lock, so the submit mutex is not taken here.
    const uint64_t retireAt = g->copyDoneValue.load();
    for (SharedTexture& t : g->scene) {
        retireLocked(t.tex12, retireAt);
        t = SharedTexture();
    }
    for (SharedTexture& t : g->depth) {
        retireLocked(t.tex12, retireAt);
        t = SharedTexture();
    }
    retireLocked(g->arma.tex12, retireAt);
    g->arma = SharedTexture();
    g->published = -1;
    g->publishedHandled = g->publishedInject = false;
    g->busyUntil[0] = g->busyUntil[1] = 0;
    g->info.width = g->info.height = 0;
    ++g->info.generation;
    if (!makeSharedTexture(g->scene[0], width, height, concrete, L"rtg shared scene 0") ||
        !makeSharedTexture(g->scene[1], width, height, concrete, L"rtg shared scene 1") ||
        !makeSharedTexture(g->depth[0], width, height, DXGI_FORMAT_R32_FLOAT, L"rtg shared depth 0") ||
        !makeSharedTexture(g->depth[1], width, height, DXGI_FORMAT_R32_FLOAT, L"rtg shared depth 1") ||
        !makeSharedTexture(g->arma, width, height, concrete, L"rtg shared arma scene")) {
        for (SharedTexture& t : g->scene) t = SharedTexture();
        for (SharedTexture& t : g->depth) t = SharedTexture();
        g->arma = SharedTexture();
        safety::trip(safety::OffReason::D3D12Unavailable, "shared textures could not be created");
        return false;
    }
    g->info.width = width;
    g->info.height = height;
    g->info.format = static_cast<uint32_t>(concrete);
    RTG_LOGI("shell", "shared textures %ux%u format %u", width, height, static_cast<unsigned>(concrete));
    return true;
}

// True while the window Arma presents to is the foreground window. The window handle is the one
// noted in resize(); the swap chain itself is never touched from Arma's draw path.
bool armaHasKeyboard() {
    const HWND window = g->outputWindow.load(std::memory_order_relaxed);
    return window && GetForegroundWindow() == window;
}

// Is this texture the swap chain's back buffer? Answered from the hooks' own record of the texture
// (marked when the swap chain handed it out), without calling into the swap chain.
bool isBackBuffer(ID3D11Resource* texture) {
    const hook::ResourceRecord* rec = hook::registry().resources.find(texture);
    return rec && rec->backBuffer && rec->alive.load(std::memory_order_relaxed);
}

// The one-key switch. Polled once per frame on Arma's render path; acts on the key going down,
// and only while Arma's window has the keyboard.
// Two more keys for the tests in docs/TESTING_B.md, with Ctrl+Shift held:
//   F9   keep Arma's current image as the reference
//   F10  compare: Arma's image with the reference (switch off) or the new image with Arma's (switch on)
void pollKeys() {
    const bool down = (GetAsyncKeyState(settings().toggleKey) & 0x8000) != 0;
    if (down && !g->keyWasDown && armaHasKeyboard()) {
        // Runtime state only: the saved setting is the start-up default and is never written here.
        const bool now = !runtimeFlags().newImage.load();
        runtimeFlags().newImage.store(now);
        RTG_LOGI("shell", "switch: %s image", now ? "new" : "original");
    }
    g->keyWasDown = down;

    const bool chord = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool f9 = chord && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    const bool f10 = chord && (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (f9 && !g->f9WasDown && armaHasKeyboard()) imagediff::requestCaptureReference();
    if (f10 && !g->f10WasDown && armaHasKeyboard()) {
        if (runtimeFlags().newImage.load()) imagediff::requestCompare(imagediff::Source::NewImage, imagediff::Source::ArmaImage);
        else imagediff::requestCompare(imagediff::Source::ArmaImage, imagediff::Source::Reference);
    }
    g->f9WasDown = f9;
    g->f10WasDown = f10;
}

void pollGpuTimers(ID3D11DeviceContext* ctx) {
    for (TimerSet& t : g->timers) {
        if (!t.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
        UINT64 begin = 0, end = 0;
        // DONOTFLUSH: never make Arma's thread push work to the GPU just for a measurement.
        if (ctx->GetData(t.disjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (ctx->GetData(t.begin.Get(), &begin, sizeof(begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (ctx->GetData(t.end.Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        t.pending = false;
        if (disjoint.Disjoint || disjoint.Frequency == 0 || end < begin) continue;
        const double ms = static_cast<double>(end - begin) * 1000.0 / static_cast<double>(disjoint.Frequency);
        g->stats.gpuMsAvg = g->stats.gpuMsAvg == 0 ? ms : g->stats.gpuMsAvg * 0.95 + ms * 0.05;
        if (ms > g->stats.gpuMsMax) g->stats.gpuMsMax = ms;
    }
}

void composeBody(ID3D11DeviceContext* ctx, uint64_t frame) {
    pollKeys();

    // Fence waits are only defined on the immediate context. If Arma records its interface on a
    // deferred context, the hook must call this on the immediate context just before it executes
    // the list that holds the first interface draw.
    if (ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        if (!g->warnedDeferred) {
            g->warnedDeferred = true;
            RTG_LOGW("shell", "composeBeforeUi called on a deferred context; original image stays");
        }
        ++g->stats.kept;
        return;
    }
    ComPtr<ID3D11DeviceContext4> ctx4;
    if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx4)))) { ++g->stats.kept; return; }

    // The target the interface is about to draw into holds Arma's finished 3D image.
    ComPtr<ID3D11RenderTargetView> rtv;
    ctx->OMGetRenderTargets(1, &rtv, nullptr);
    if (!rtv) { ++g->stats.kept; return; }
    ComPtr<ID3D11Resource> targetResource;
    rtv->GetResource(&targetResource);
    ComPtr<ID3D11Texture2D> target;
    if (!targetResource || FAILED(targetResource.As(&target))) { ++g->stats.kept; return; }
    // Only ever the swap chain's back buffer: any other target bound here is Arma's business.
    if (!isBackBuffer(targetResource.Get())) {
        if (!g->warnedTarget) {
            g->warnedTarget = true;
            RTG_LOGW("shell", "the interface is not being drawn into the back buffer; original image stays");
        }
        ++g->stats.kept;
        return;
    }
    D3D11_TEXTURE2D_DESC td = {};
    target->GetDesc(&td);

    pollGpuTimers(ctx);

    std::shared_ptr<const FrameSnapshot> snapshot = frameExchange().latest();
    const bool viewHandled = snapshot && rendererHandles(*snapshot);

    bool show = false, captureArma = false;
    uint64_t composeValue = 0, waitValue = 0;
    ComPtr<ID3D11Texture2D> source, armaCopy;
    {
        std::lock_guard<std::mutex> lock(g->lock);
        collectRetiredLocked();
        // The shared textures are sized by the Resize hook only. Until they match, Arma's image stays.
        const bool match = td.SampleDesc.Count == 1 && td.ArraySize == 1 && g->info.width == td.Width && g->info.height == td.Height &&
                           formatFamily(td.Format) != 0 &&
                           formatFamily(td.Format) == formatFamily(static_cast<DXGI_FORMAT>(g->info.format)) && g->arma.tex11;
        if (!match && !g->warnedTarget) {
            g->warnedTarget = true;
            RTG_LOGW("shell", "interface target %ux%u format %u samples %u cannot be composed into; original image stays",
                     td.Width, td.Height, static_cast<unsigned>(td.Format), td.SampleDesc.Count);
        }
        if (match) {
            captureArma = g->armaCapture && !g->armaLocked;
            // An image already put under Arma's remaining passes this frame must not be copied over them.
            show = settings().enabled && runtimeFlags().newImage.load() && viewHandled && g->published >= 0 && g->publishedHandled &&
                   g->injectedFrame != frame && frame >= g->publishedFrame && frame - g->publishedFrame <= kMaxImageAgeFrames;
            if (show || captureArma) composeValue = ++g->composeIssued;
            if (captureArma) armaCopy = g->arma.tex11;
            if (show) {
                // Registered under the lock: the copy queue will not overwrite this texture until
                // 'composed' reaches composeValue.
                g->busyUntil[g->published] = composeValue;
                waitValue = g->publishedValue;
                source = g->scene[g->published].tex11;
            }
        }
    }
    if (!show && !captureArma) { ++g->stats.kept; return; }

    TimerSet& timer = g->timers[g->timerNext];
    const bool timed = timer.disjoint && !timer.pending;
    if (timed) {
        ctx->Begin(timer.disjoint.Get());
        ctx->End(timer.begin.Get());
    }
    if (captureArma) ctx->CopyResource(armaCopy.Get(), target.Get());
    if (show) {
        ctx4->Wait(g->rendered11.Get(), waitValue);          // GPU-side wait; returns at once on the CPU
        ctx->CopyResource(target.Get(), source.Get());
        ++g->stats.composed;
    } else {
        ++g->stats.kept;
    }
    ctx4->Signal(g->composed11.Get(), composeValue);
    if (timed) {
        ctx->End(timer.end.Get());
        ctx->End(timer.disjoint.Get());
        timer.pending = true;
        g->timerNext = (g->timerNext + 1) % kTimerSets;
    }
}

}  // namespace

bool init(ID3D11Device* armaDevice) {
    if (g && g->ready) return true;
    if (!armaDevice) return false;
    try {
        hook::Bypass bypass;   // creating queries and opening shared objects on Arma's device is ours, not Arma's
        delete g;
        g = new State();
        g->dev11 = armaDevice;
        if (FAILED(g->dev11.As(&g->dev11_1)) || FAILED(g->dev11.As(&g->dev11_5))) {
            safety::trip(safety::OffReason::D3D12Unavailable, "Direct3D 11.4 not available (needs Windows 10 1703 or later)");
            return false;
        }
        // Same adapter as Arma: shared textures only work within one adapter.
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> armaAdapter;
        DXGI_ADAPTER_DESC armaDesc = {};
        if (FAILED(g->dev11.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&armaAdapter)) || FAILED(armaAdapter->GetDesc(&armaDesc))) {
            safety::trip(safety::OffReason::D3D12Unavailable, "could not read Arma's graphics adapter");
            return false;
        }
        ComPtr<IDXGIFactory4> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
            FAILED(factory->EnumAdapterByLuid(armaDesc.AdapterLuid, IID_PPV_ARGS(&g->adapter)))) {
            safety::trip(safety::OffReason::D3D12Unavailable, "Arma's graphics adapter not found for Direct3D 12");
            return false;
        }
        g->caps.dedicatedVideoMemory = armaDesc.DedicatedVideoMemory;

        g->dev12 = createWithOwnSdk(g->adapter.Get());
        g->caps.agilitySdk = g->dev12 != nullptr;
        if (!g->dev12 && FAILED(D3D12CreateDevice(g->adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&g->dev12)))) {
            safety::trip(safety::OffReason::D3D12Unavailable, "Direct3D 12 device could not be created on Arma's adapter");
            return false;
        }
        if (!checkFeatures(g->dev12.Get(), g->caps)) return false;

        D3D12_COMMAND_QUEUE_DESC qd = {};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (failed(g->dev12->CreateCommandQueue(&qd, IID_PPV_ARGS(&g->queue)), "CreateCommandQueue") ||
            failed(g->dev12->CreateCommandQueue(&qd, IID_PPV_ARGS(&g->shellQueue)), "CreateCommandQueue(shell)") ||
            !makeSharedFence(g->rendered12, g->rendered11, "CreateFence(rendered)") ||
            !makeSharedFence(g->composed12, g->composed11, "CreateFence(composed)") ||
            failed(g->dev12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g->copyDone)), "CreateFence(copyDone)")) {
            safety::trip(safety::OffReason::D3D12Unavailable, "Direct3D 12 queues or shared fences could not be created");
            return false;
        }
        g->queue->SetName(L"rtg render queue");
        g->shellQueue->SetName(L"rtg shell queue");
        g->copyDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        for (auto& a : g->copyAlloc) {
            if (failed(g->dev12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)), "CreateCommandAllocator")) {
                safety::trip(safety::OffReason::D3D12Unavailable, "Direct3D 12 command allocator could not be created");
                return false;
            }
        }
        if (failed(g->dev12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g->copyAlloc[0].Get(), nullptr,
                                               IID_PPV_ARGS(&g->copyList)), "CreateCommandList")) {
            safety::trip(safety::OffReason::D3D12Unavailable, "Direct3D 12 command list could not be created");
            return false;
        }
        g->copyList->Close();

        // Timer queries are optional: without them the GPU cost is simply not reported.
        for (TimerSet& t : g->timers) {
            D3D11_QUERY_DESC d = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
            D3D11_QUERY_DESC ts = {D3D11_QUERY_TIMESTAMP, 0};
            if (FAILED(armaDevice->CreateQuery(&d, &t.disjoint)) || FAILED(armaDevice->CreateQuery(&ts, &t.begin)) ||
                FAILED(armaDevice->CreateQuery(&ts, &t.end))) {
                t = TimerSet();
            }
        }
        // Off until cut-over stops some of Arma's passes; cut-over only calls it then.
        cutover::setInjectFunction(&inject);
        cutover::setInjectReadyFunction(&injectReady);
        g->ready = true;
        RTG_LOGI("shell", "D3D12 device ready: %s runtime, shader model %x.%x, binding tier %d, mesh shaders %s",
                 g->caps.agilitySdk ? "own Agility SDK" : "Windows", g->caps.shaderModel >> 4, g->caps.shaderModel & 0xF,
                 g->caps.bindingTier, g->caps.meshShaders ? "yes" : "no");
        return true;
    } catch (const std::exception& e) {
        safety::trip(safety::OffReason::D3D12Unavailable, e.what());
    } catch (...) {
        safety::trip(safety::OffReason::D3D12Unavailable, "unknown failure creating the Direct3D 12 device");
    }
    return false;
}

void shutdown() {
    if (!g) return;
    cutover::setInjectFunction(nullptr);
    cutover::setInjectReadyFunction(nullptr);
    detail::releaseInjectObjects();
    g->ready = false;
    // Let both queues drain before anything they use is released.
    if (g->shellQueue && g->copyDone) {
        uint64_t value = 0;
        {
            std::lock_guard<std::mutex> submit(g->submitMutex);
            value = ++g->copyDoneValue;
            g->shellQueue->Signal(g->copyDone.Get(), value);
        }
        detail::waitShellDone(value);
    }
    if (g->queue && g->copyDone) {
        ComPtr<ID3D12Fence> drain;
        if (SUCCEEDED(g->dev12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&drain))) && g->copyDoneEvent &&
            SUCCEEDED(g->queue->Signal(drain.Get(), 1)) && SUCCEEDED(drain->SetEventOnCompletion(1, g->copyDoneEvent))) {
            WaitForSingleObject(g->copyDoneEvent, 2000);
        }
    }
    if (g->copyDoneEvent) CloseHandle(g->copyDoneEvent);
    delete g;
    g = nullptr;
}

bool ready() { return g && g->ready; }
ID3D12Device* device12() { return g ? g->dev12.Get() : nullptr; }
ID3D12CommandQueue* queue12() { return g ? g->queue.Get() : nullptr; }
const Caps& caps() {
    static const Caps none;
    return g ? g->caps : none;
}

bool resize(uint32_t width, uint32_t height, uint32_t dxgiFormat) {
    if (!ready()) return false;
    try {
        hook::Bypass bypass;
        // The only place the swap chain is asked anything: resize() is called from the Resize hook
        // and at start-up, both while the caller holds the swap chain alive.
        DXGI_SWAP_CHAIN_DESC desc = {};
        IDXGISwapChain* swapChain = hook::armaSwapChain();
        if (swapChain && SUCCEEDED(swapChain->GetDesc(&desc))) g->outputWindow.store(desc.OutputWindow, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(g->lock);
        g->warnedTarget = false;
        return resizeLocked(width, height, static_cast<DXGI_FORMAT>(dxgiFormat));
    } catch (...) {
        safety::trip(safety::OffReason::D3D12Unavailable, "resize of the shared textures failed");
        return false;
    }
}

TargetInfo targetInfo() {
    if (!g) return TargetInfo();
    std::lock_guard<std::mutex> lock(g->lock);
    return g->info;
}

// Raw pointers below stay valid until the next resize; callers that keep them across frames
// compare targetInfo().generation.
ID3D12Resource* sceneColor12() {
    if (!g) return nullptr;
    std::lock_guard<std::mutex> lock(g->lock);
    return g->published >= 0 ? g->scene[g->published].tex12.Get() : g->scene[0].tex12.Get();
}
ID3D11Texture2D* sceneColor11() {
    if (!g) return nullptr;
    std::lock_guard<std::mutex> lock(g->lock);
    return g->published >= 0 ? g->scene[g->published].tex11.Get() : g->scene[0].tex11.Get();
}
ID3D11Texture2D* armaScene11() {
    if (!g) return nullptr;
    std::lock_guard<std::mutex> lock(g->lock);
    return g->arma.tex11.Get();
}
ID3D12Resource* armaScene12() {
    if (!g) return nullptr;
    std::lock_guard<std::mutex> lock(g->lock);
    return g->arma.tex12.Get();
}
void setArmaSceneCapture(bool on) {
    if (!g) return;
    std::lock_guard<std::mutex> lock(g->lock);
    g->armaCapture = on;
}
ID3D12Fence* copyDoneFence() { return g ? g->copyDone.Get() : nullptr; }

void signalRendered12(uint64_t frame) {
    if (!ready()) return;
    std::lock_guard<std::mutex> submit(g->submitMutex);
    uint64_t value = 0;
    {
        std::lock_guard<std::mutex> lock(g->lock);
        // Fence values only go up; a repeated or older frame number still gets a new value.
        value = g->renderedValue = (frame > g->renderedValue) ? frame : g->renderedValue + 1;
    }
    g->shellQueue->Signal(g->rendered12.Get(), value);
}

bool waitRendered11(ID3D11DeviceContext* ctx, uint64_t frame) {
    if (!ready() || !ctx || ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    ComPtr<ID3D11DeviceContext4> ctx4;
    if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx4)))) return false;
    {
        // Waiting for a value that was never signalled would stall Arma's GPU work for good.
        std::lock_guard<std::mutex> lock(g->lock);
        if (frame > g->renderedValue) return false;
    }
    return SUCCEEDED(ctx4->Wait(g->rendered11.Get(), frame));
}

uint64_t submitSceneCopy(ID3D12Resource* srcColor, ID3D12Fence* srcDone, uint64_t srcDoneValue, uint64_t frame, bool handled) {
    SceneSubmit s;
    s.color = srcColor;
    s.srcDone = srcDone;
    s.srcDoneValue = srcDoneValue;
    s.frame = frame;
    s.showBeforeUi = handled;
    return submitScene(s);
}

uint64_t submitScene(const SceneSubmit& s) {
    if (!ready()) return 0;
    ID3D12Resource* const srcColor = s.color;
    const uint64_t frame = s.frame;
    std::lock_guard<std::mutex> submit(g->submitMutex);
    ComPtr<ID3D12Resource> dest, depthDest;
    int index = -1;
    uint64_t busy = 0, generation = 0, renderedValue = 0;
    bool withDepth = false;
    {
        std::lock_guard<std::mutex> lock(g->lock);
        collectRetiredLocked();
        bool usable = (s.showBeforeUi || s.showAtInjection) && srcColor && g->scene[0].tex12;
        if (usable) {
            const D3D12_RESOURCE_DESC s = srcColor->GetDesc();
            usable = s.Width == g->info.width && s.Height == g->info.height &&
                     formatFamily(s.Format) == formatFamily(static_cast<DXGI_FORMAT>(g->info.format));
        }
        if (usable && s.showAtInjection && s.depth && g->depth[0].tex12) {
            const D3D12_RESOURCE_DESC d = s.depth->GetDesc();
            // A whole-texture copy into R32_FLOAT needs the same size and the 32-bit depth family.
            withDepth = d.Width == g->info.width && d.Height == g->info.height && d.SampleDesc.Count == 1 &&
                        (d.Format == DXGI_FORMAT_R32_TYPELESS || d.Format == DXGI_FORMAT_D32_FLOAT);
        }
        if (!usable || !(s.showBeforeUi || withDepth)) {
            g->publishedHandled = g->publishedInject = false;   // Arma's image is shown until a complete frame arrives
            return 0;
        }
        // Always write the texture D3D11 is not being pointed at.
        index = g->published == 0 ? 1 : 0;
        dest = g->scene[index].tex12;
        if (withDepth) depthDest = g->depth[index].tex12;
        busy = g->busyUntil[index];
        generation = g->info.generation;
    }

    // Allocators go round; one is reused only when the GPU has finished the list recorded from it.
    const uint32_t slot = g->copyAllocNext;
    if (g->copyDone->GetCompletedValue() < g->copyAllocBusyUntil[slot]) {
        // Earlier copies are still waiting for Arma's side (it has stopped drawing, or is far behind).
        // Give this image up rather than wait: the one on screen stays until Arma moves again.
        std::lock_guard<std::mutex> lock(g->lock);
        g->publishedHandled = g->publishedInject = false;
        return 0;
    }
    g->copyAllocNext = (g->copyAllocNext + 1) % kCopyAllocators;
    if (failed(g->copyAlloc[slot]->Reset(), "copy allocator Reset") ||
        failed(g->copyList->Reset(g->copyAlloc[slot].Get(), nullptr), "copy list Reset")) {
        safety::trip(safety::OffReason::D3D12Unavailable, "scene copy could not be recorded");
        return 0;
    }
    g->copyList->CopyResource(dest.Get(), srcColor);
    if (withDepth) {
        // The renderer's queue is idle on this texture until copyDone (it waits on the value returned
        // here), so the state change and its undo are safe on this queue.
        D3D12_RESOURCE_BARRIER b = {};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = s.depth;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        g->copyList->ResourceBarrier(1, &b);
        g->copyList->CopyResource(depthDest.Get(), s.depth);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        g->copyList->ResourceBarrier(1, &b);
    }
    if (failed(g->copyList->Close(), "copy list Close")) {
        safety::trip(safety::OffReason::D3D12Unavailable, "scene copy could not be recorded");
        return 0;
    }
    {
        // Fence values only go up; a repeated or older frame number still gets a new value.
        std::lock_guard<std::mutex> lock(g->lock);
        renderedValue = g->renderedValue = (frame > g->renderedValue) ? frame : g->renderedValue + 1;
    }
    if (s.srcDone) g->shellQueue->Wait(s.srcDone, s.srcDoneValue);
    if (busy) g->shellQueue->Wait(g->composed12.Get(), busy);
    ID3D12CommandList* lists[] = {g->copyList.Get()};
    g->shellQueue->ExecuteCommandLists(1, lists);
    g->shellQueue->Signal(g->rendered12.Get(), renderedValue);
    const uint64_t doneValue = ++g->copyDoneValue;
    g->shellQueue->Signal(g->copyDone.Get(), doneValue);
    g->copyAllocBusyUntil[slot] = doneValue;
    {
        std::lock_guard<std::mutex> lock(g->lock);
        retireLocked(dest, doneValue);   // keeps the texture alive across a resize during the copy
        retireLocked(depthDest, doneValue);
        if (generation == g->info.generation) {
            g->published = index;
            g->publishedFrame = frame;
            g->publishedValue = renderedValue;
            g->publishedHandled = s.showBeforeUi;
            g->publishedInject = withDepth;
            g->publishedReversedZ = s.reversedZ;
            g->publishedArmaReversedZ = s.armaReversedZ;
            g->publishedDepthScale = s.depthToArmaScale;
            g->publishedDepthBias = s.depthToArmaBias;
        }
    }
    return doneValue;
}

void composeBeforeUi(ID3D11DeviceContext* ctx, uint64_t frame) {
    if (!ready() || !ctx || !safety::active()) return;
    const double start = shell::nowMs();
    t_insideShell = true;
    try {
        hook::Bypass bypass;   // our own D3D11 calls must not be recorded as Arma's
        composeBody(ctx, frame);
    } catch (...) {
        safety::trip(safety::OffReason::D3D12Unavailable, "compose before the interface failed");
    }
    t_insideShell = false;
    if (!g) return;   // shut down underneath us: nothing left to count into
    const double ms = shell::nowMs() - start;
    g->stats.cpuMsAvg = g->stats.samples == 0 ? ms : g->stats.cpuMsAvg * 0.95 + ms * 0.05;
    if (ms > g->stats.cpuMsMax) g->stats.cpuMsMax = ms;
    ++g->stats.samples;
}

bool injectReady(uint64_t recordingFrame) {
    if (!ready() || !safety::active()) return false;
    std::lock_guard<std::mutex> lock(g->lock);
    return detail::injectReadyLocked(recordingFrame);
}

bool inject(ID3D11DeviceContext* immediate, uint64_t recordingFrame, PassKind next) {
    if (!ready() || !immediate || !safety::active()) return false;
    const bool wasInside = t_insideShell;
    t_insideShell = true;
    bool drawn = false;
    try {
        hook::Bypass bypass;   // our own D3D11 calls must not be recorded as Arma's
        drawn = detail::injectBody(immediate, recordingFrame, next);
    } catch (...) {
        safety::trip(safety::OffReason::D3D12Unavailable, "putting the new image under Arma's remaining passes failed");
    }
    t_insideShell = wasInside;
    return drawn;
}

// Written on Arma's render thread, read from others for display only; a torn read costs nothing.
ShellStats shellStats() { return g ? g->stats : ShellStats(); }
void resetShellStats() {
    if (g) g->stats = ShellStats();
}
bool insideShellCall() { return t_insideShell; }

namespace detail {
ID3D11Device* device11() { return g->dev11.Get(); }

// Asked by cut-over at the start of a frame, before any of Arma's draws are skipped: is there an image
// with depth recent enough to inject? Same tests as beginInject, without reserving anything.
bool injectReadyLocked(uint64_t frame) {
    if (g->published < 0 || !g->publishedInject || !g->depth[g->published].tex11) return false;
    return frame >= g->publishedFrame && frame - g->publishedFrame <= kMaxImageAgeFrames;
}

bool beginInject(uint64_t frame, InjectSource& out, const char*& whyNot) {
    std::lock_guard<std::mutex> lock(g->lock);
    collectRetiredLocked();
    if (g->published < 0 || !g->publishedInject || !g->depth[g->published].tex11) {
        whyNot = "the renderer has no complete image with depth for this frame";
        return false;
    }
    if (frame < g->publishedFrame || frame - g->publishedFrame > kMaxImageAgeFrames) {
        whyNot = "the renderer's newest image is too old";
        return false;
    }
    out.color = g->scene[g->published].tex11;
    out.depth = g->depth[g->published].tex11;
    out.width = g->info.width;
    out.height = g->info.height;
    out.colorFormat = g->info.format;
    out.reversedZ = g->publishedReversedZ;
    out.armaReversedZ = g->publishedArmaReversedZ;
    out.depthScale = g->publishedDepthScale;
    out.depthBias = g->publishedDepthBias;
    out.waitValue = g->publishedValue;
    // Registered under the lock: the copy queue will not overwrite either texture until 'composed'
    // reaches this value, so endInject must be called whatever happens next.
    out.composeValue = ++g->composeIssued;
    g->busyUntil[g->published] = out.composeValue;
    return true;
}

void waitForImage(ID3D11DeviceContext4* ctx, const InjectSource& source) {
    ctx->Wait(g->rendered11.Get(), source.waitValue);   // GPU-side wait; returns at once on the CPU
}

void endInject(ID3D11DeviceContext4* ctx, const InjectSource& source, uint64_t frame, bool drew) {
    ctx->Signal(g->composed11.Get(), source.composeValue);
    if (!drew) return;
    ++g->stats.injected;
    std::lock_guard<std::mutex> lock(g->lock);
    g->injectedFrame = frame;
}

void countInjectRefused() { ++g->stats.injectRefused; }


ID3D12CommandQueue* shellQueue() { return g ? g->shellQueue.Get() : nullptr; }
std::mutex& shellSubmitMutex() { return g->submitMutex; }
uint64_t signalShellDone() {
    const uint64_t value = ++g->copyDoneValue;
    g->shellQueue->Signal(g->copyDone.Get(), value);
    return value;
}
void waitShellDone(uint64_t value) {
    if (!g || !g->copyDoneEvent || g->copyDone->GetCompletedValue() >= value) return;
    if (SUCCEEDED(g->copyDone->SetEventOnCompletion(value, g->copyDoneEvent))) WaitForSingleObject(g->copyDoneEvent, 5000);
}
ID3D12Fence* composedFence12() { return g ? g->composed12.Get() : nullptr; }
uint64_t lockArmaScene() {
    std::lock_guard<std::mutex> lock(g->lock);
    g->armaLocked = true;
    return g->composeIssued;
}
void unlockArmaScene() {
    std::lock_guard<std::mutex> lock(g->lock);
    g->armaLocked = false;
}
ComPtr<ID3D12Resource> publishedScene12() {
    std::lock_guard<std::mutex> lock(g->lock);
    return g->published >= 0 ? g->scene[g->published].tex12 : ComPtr<ID3D12Resource>();
}
void retire(ComPtr<IUnknown> object) {
    if (!g) return;   // nothing is queued any more: releasing now is safe
    std::lock_guard<std::mutex> lock(g->lock);
    retireLocked(std::move(object), g->copyDoneValue.load());
}

}  // namespace detail
}  // namespace rtg::interop
