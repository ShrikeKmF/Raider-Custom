// Image difference on the GPU. Runs on the shell's queue so it is ordered with the scene copies.
#include "d3d12/image_diff.h"
#include "d3d12/interop.h"
#include "d3d12/shell_internal.h"
#include "d3d12/shell_util.h"
#include "core/config.h"
#include "core/log.h"

#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace rtg::imagediff {
namespace {

struct State {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12RootSignature> rootSig;
    ComPtr<ID3D12PipelineState> pso;
    ComPtr<ID3D12DescriptorHeap> heap;       // 0,1: the two images; 2: the tile buffer
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Resource> reference;        // kept in NON_PIXEL_SHADER_RESOURCE
    ComPtr<ID3D12Resource> tiles, readback;
    uint32_t tileCapacity = 0;
    uint32_t descriptorSize = 0;

    std::atomic<bool> wantReference{false}, wantCompare{false};
    std::atomic<int> sourceA{0}, sourceB{0};
    std::mutex resultMutex;
    Result result;
};
State* g = nullptr;

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

bool makeBuffer(uint64_t size, D3D12_HEAP_TYPE heapType, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state,
                ComPtr<ID3D12Resource>& out) {
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = heapType;
    return SUCCEEDED(g->device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&out)));
}

bool beginList() {
    return SUCCEEDED(g->alloc->Reset()) && SUCCEEDED(g->list->Reset(g->alloc.Get(), nullptr));
}

// Submits the list on the shell queue after 'composed' has reached waitValue, and waits for it.
void runList(uint64_t waitValue) {
    uint64_t done = 0;
    {
        std::lock_guard<std::mutex> submit(interop::detail::shellSubmitMutex());
        ID3D12CommandQueue* queue = interop::detail::shellQueue();
        if (waitValue) queue->Wait(interop::detail::composedFence12(), waitValue);
        ID3D12CommandList* lists[] = {g->list.Get()};
        queue->ExecuteCommandLists(1, lists);
        done = interop::detail::signalShellDone();
    }
    interop::detail::waitShellDone(done);
}

// The reference follows the size and format of Arma's image copy.
bool ensureReference(const D3D12_RESOURCE_DESC& like) {
    if (g->reference) {
        const D3D12_RESOURCE_DESC have = g->reference->GetDesc();
        if (have.Width == like.Width && have.Height == like.Height && have.Format == like.Format) return true;
        interop::detail::retire(g->reference);
        g->reference.Reset();
    }
    D3D12_RESOURCE_DESC d = like;
    d.Flags = D3D12_RESOURCE_FLAG_NONE;
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    return SUCCEEDED(g->device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                        nullptr, IID_PPV_ARGS(&g->reference)));
}

void captureReference() {
    ComPtr<ID3D12Resource> arma = interop::armaScene12();
    if (!arma) return;
    const uint64_t waitValue = interop::detail::lockArmaScene();
    if (ensureReference(arma->GetDesc()) && beginList()) {
        D3D12_RESOURCE_BARRIER b = transition(g->reference.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        g->list->ResourceBarrier(1, &b);
        g->list->CopyResource(g->reference.Get(), arma.Get());
        b = transition(g->reference.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        g->list->ResourceBarrier(1, &b);
        if (SUCCEEDED(g->list->Close())) {
            runList(waitValue);
            RTG_LOGI("imagediff", "reference image captured");
        }
    }
    interop::detail::unlockArmaScene();
}

ComPtr<ID3D12Resource> resolve(Source s) {
    switch (s) {
        case Source::NewImage: return interop::detail::publishedScene12();
        case Source::ArmaImage: return ComPtr<ID3D12Resource>(interop::armaScene12());
        case Source::Reference: return g->reference;
    }
    return ComPtr<ID3D12Resource>();
}

void compare(Source sa, Source sb) {
    const bool usesArma = sa == Source::ArmaImage || sb == Source::ArmaImage;
    const uint64_t waitValue = usesArma ? interop::detail::lockArmaScene() : 0;
    ComPtr<ID3D12Resource> a = resolve(sa), b = resolve(sb);
    Result r;
    do {
        if (!a || !b) { RTG_LOGW("imagediff", "comparison skipped: an image is missing"); break; }
        const D3D12_RESOURCE_DESC da = a->GetDesc(), db = b->GetDesc();
        if (da.Width != db.Width || da.Height != db.Height) { RTG_LOGW("imagediff", "comparison skipped: sizes differ"); break; }
        const uint32_t width = static_cast<uint32_t>(da.Width), height = da.Height;
        const uint32_t tilesX = (width + 7) / 8, tilesY = (height + 7) / 8, tileCount = tilesX * tilesY;
        if (tileCount > g->tileCapacity) {
            if (g->tiles) interop::detail::retire(g->tiles);
            if (g->readback) interop::detail::retire(g->readback);
            g->tiles.Reset();
            g->readback.Reset();
            if (!makeBuffer(uint64_t(tileCount) * 16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, g->tiles) ||
                !makeBuffer(uint64_t(tileCount) * 16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE,
                            D3D12_RESOURCE_STATE_COPY_DEST, g->readback)) {
                g->tileCapacity = 0;
                break;
            }
            g->tileCapacity = tileCount;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE h = g->heap->GetCPUDescriptorHandleForHeapStart();
        g->device->CreateShaderResourceView(a.Get(), nullptr, h);
        h.ptr += g->descriptorSize;
        g->device->CreateShaderResourceView(b.Get(), nullptr, h);
        h.ptr += g->descriptorSize;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
        uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.NumElements = g->tileCapacity;
        uav.Buffer.StructureByteStride = 16;
        g->device->CreateUnorderedAccessView(g->tiles.Get(), nullptr, &uav, h);

        if (!beginList()) break;
        ID3D12DescriptorHeap* heaps[] = {g->heap.Get()};
        g->list->SetDescriptorHeaps(1, heaps);
        g->list->SetComputeRootSignature(g->rootSig.Get());
        g->list->SetPipelineState(g->pso.Get());
        struct { uint32_t width, height, tilesX; float limit; } params = {width, height, tilesX, settings().imageDiffLimit};
        g->list->SetComputeRoot32BitConstants(0, 4, &params, 0);
        g->list->SetComputeRootDescriptorTable(1, g->heap->GetGPUDescriptorHandleForHeapStart());
        // The shared images are simultaneous-access textures in COMMON; reading them needs no barrier.
        g->list->Dispatch((tilesX + 7) / 8, (tilesY + 7) / 8, 1);
        D3D12_RESOURCE_BARRIER bar = transition(g->tiles.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        g->list->ResourceBarrier(1, &bar);
        g->list->CopyBufferRegion(g->readback.Get(), 0, g->tiles.Get(), 0, uint64_t(tileCount) * 16);
        bar = transition(g->tiles.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        g->list->ResourceBarrier(1, &bar);
        if (FAILED(g->list->Close())) break;
        runList(waitValue);

        void* mapped = nullptr;
        const D3D12_RANGE range = {0, size_t(tileCount) * 16};
        if (FAILED(g->readback->Map(0, &range, &mapped))) break;
        const float* t = static_cast<const float*>(mapped);
        double sum = 0, over = 0, count = 0;
        float largest = 0;
        for (uint32_t i = 0; i < tileCount; ++i, t += 4) {
            sum += t[0];
            if (t[1] > largest) largest = t[1];
            over += t[2];
            count += t[3];
        }
        const D3D12_RANGE none = {0, 0};
        g->readback->Unmap(0, &none);
        if (count <= 0) break;
        r.valid = true;
        r.mean = static_cast<float>(sum / count);
        r.max = largest;
        r.fractionOver = static_cast<float>(over / count);
        r.width = width;
        r.height = height;
    } while (false);
    if (usesArma) interop::detail::unlockArmaScene();
    std::lock_guard<std::mutex> lock(g->resultMutex);
    r.serial = g->result.serial + 1;
    g->result = r;
    if (r.valid) RTG_LOGI("imagediff", "mean %.5f max %.5f over-limit %.3f%% (%ux%u)", r.mean, r.max, r.fractionOver * 100.0f, r.width, r.height);
}

}  // namespace

bool init(ID3D12Device* device) {
    if (g) return true;
    if (!device || !interop::ready()) return false;
    const std::vector<uint8_t> cs = shell::loadShaderBlob("image_diff_cs");
    if (cs.empty()) return false;
    State* s = new State();
    g = s;
    s->device = device;

    D3D12_DESCRIPTOR_RANGE ranges[2] = {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = 2;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = 1;
    ranges[1].OffsetInDescriptorsFromTableStart = 2;
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.Num32BitValues = 4;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 2;
    params[1].DescriptorTable.pDescriptorRanges = ranges;
    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2;
    rs.pParameters = params;
    ComPtr<ID3DBlob> blob, error;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
    pd.CS = {cs.data(), cs.size()};
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 3;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    bool ok = SUCCEEDED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &error)) &&
              SUCCEEDED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s->rootSig)));
    if (ok) {
        pd.pRootSignature = s->rootSig.Get();
        ok = SUCCEEDED(device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&s->pso))) &&
             SUCCEEDED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&s->heap))) &&
             SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s->alloc))) &&
             SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s->alloc.Get(), nullptr, IID_PPV_ARGS(&s->list)));
    }
    if (!ok) {
        RTG_LOGE("imagediff", "could not create the image-difference pipeline");
        g = nullptr;
        delete s;
        return false;
    }
    s->list->Close();
    s->descriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

void shutdown() {
    // Every list this tool submits is waited for in runList, so nothing is in flight here.
    delete g;
    g = nullptr;
}

void requestCaptureReference() {
    if (g) g->wantReference = true;
}
void requestCompare(Source a, Source b) {
    if (!g) return;
    g->sourceA = static_cast<int>(a);
    g->sourceB = static_cast<int>(b);
    g->wantCompare = true;
}

void service() {
    if (!g || !interop::ready()) return;
    if (g->wantReference.exchange(false)) captureReference();
    if (g->wantCompare.exchange(false)) compare(static_cast<Source>(g->sourceA.load()), static_cast<Source>(g->sourceB.load()));
}

Result lastResult() {
    if (!g) return Result();
    std::lock_guard<std::mutex> lock(g->resultMutex);
    return g->result;
}

}  // namespace rtg::imagediff
