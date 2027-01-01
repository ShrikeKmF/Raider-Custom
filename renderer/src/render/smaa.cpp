#include "render/smaa.h"
#include "core/log.h"
#include "d3d12/shell_internal.h"
#include "d3d12/shell_util.h"

// Lookup textures of the SMAA reference implementation (MIT, see third_party/smaa/LICENSE.txt).
#include "render/third_party/smaa/AreaTex.h"
#include "render/third_party/smaa/SearchTex.h"

#include <cstring>
#include <memory>

namespace rtg::render {
namespace {

constexpr DXGI_FORMAT kEdgesFormat = DXGI_FORMAT_R8G8_UNORM;
constexpr DXGI_FORMAT kWeightsFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr D3D12_RESOURCE_STATES kSampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr D3D12_RESOURCE_STATES kTarget = D3D12_RESOURCE_STATE_RENDER_TARGET;

// Matches SmaaRoot in shaders/smaa.hlsli.
struct SmaaRoot {
    uint32_t colorSrv, edgesSrv, weightsSrv, areaSrv, searchSrv;
    float width, height;
    uint32_t pad;
};
static_assert(sizeof(SmaaRoot) == 32, "eight root constants");

D3D12_RESOURCE_DESC textureDesc(uint32_t width, uint32_t height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = width;
    d.Height = height;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Flags = flags;
    return d;
}

// Copies a small single-level texture out of upload memory.
bool uploadLookup(ID3D12GraphicsCommandList* cmd, UploadRing& ring, ID3D12Resource* texture, const unsigned char* bytes,
                  uint32_t width, uint32_t height, uint32_t pitch, DXGI_FORMAT format) {
    const uint32_t rowPitch = (pitch + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
    const UploadSlice slice = ring.alloc(uint64_t(rowPitch) * height, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!slice.cpu) return false;
    for (uint32_t y = 0; y < height; ++y) std::memcpy(slice.cpu + size_t(y) * rowPitch, bytes + size_t(y) * pitch, pitch);
    D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
    dst.pResource = texture;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = slice.res;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Offset = slice.offset;
    src.PlacedFootprint.Footprint = {format, width, height, 1, rowPitch};
    cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    const D3D12_RESOURCE_BARRIER b = transitionBarrier(texture, D3D12_RESOURCE_STATE_COPY_DEST, kSampled);
    cmd->ResourceBarrier(1, &b);
    return true;
}

}  // namespace

bool Smaa::init(Gpu& gpu, ID3D12RootSignature* rootSig) {
    rootSig_ = rootSig;
    vs_ = shell::loadShaderBlob("smaa_vs");
    ps_[0] = shell::loadShaderBlob("smaa_edge_ps");
    ps_[1] = shell::loadShaderBlob("smaa_weight_ps");
    ps_[2] = shell::loadShaderBlob("smaa_blend_ps");
    if (vs_.empty() || ps_[0].empty() || ps_[1].empty() || ps_[2].empty()) return false;
    if (!gpu.createTexture(textureDesc(AREATEX_WIDTH, AREATEX_HEIGHT, DXGI_FORMAT_R8G8_UNORM, D3D12_RESOURCE_FLAG_NONE),
                           D3D12_RESOURCE_STATE_COPY_DEST, nullptr, L"rtg smaa area", area_) ||
        !gpu.createTexture(textureDesc(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, DXGI_FORMAT_R8_UNORM, D3D12_RESOURCE_FLAG_NONE),
                           D3D12_RESOURCE_STATE_COPY_DEST, nullptr, L"rtg smaa search", search_)) {
        RTG_LOGW("render", "SMAA lookup textures could not be created");
        return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 3;
    if (FAILED(gpu.device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)))) return false;
    rtvSize_ = gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    areaSrv_ = gpu.allocSlot();
    searchSrv_ = gpu.allocSlot();
    gpu.device->CreateShaderResourceView(area_->GetResource(), nullptr, gpu.slotCpu(areaSrv_));
    gpu.device->CreateShaderResourceView(search_->GetResource(), nullptr, gpu.slotCpu(searchSrv_));
    lookupsUploaded_ = false;
    ready_ = true;
    return true;
}

void Smaa::shutdown(Gpu& gpu) {
    for (uint32_t* slot : {&areaSrv_, &searchSrv_, &edgesSrv_, &weightsSrv_}) {
        if (*slot != kNone && gpu.device) gpu.freeSlot(*slot);
        *slot = kNone;
    }
    for (auto& p : pso_) p.Reset();
    area_.Reset(); search_.Reset(); edges_.Reset(); weights_.Reset(); output_.Reset();
    rtvHeap_.Reset();
    width_ = height_ = 0;
    ready_ = false;
}

void Smaa::dropOutput() {
    if (output_) interop::detail::retire(output_);
    output_.Reset();
}

bool Smaa::resize(Gpu& gpu, uint32_t width, uint32_t height, DXGI_FORMAT colorFormat) {
    if (!ready_) return false;
    if (output_ && width == width_ && height == height_ && colorFormat == blendFormat_) return true;
    // The old ones may still be in use by frames in flight, and so may their views: fresh slots.
    dropOutput();
    for (ComPtr<D3D12MA::Allocation>* t : {std::addressof(edges_), std::addressof(weights_)}) {
        if (*t) gpu.retire(*t);
        t->Reset();
    }
    gpu.freeSlot(edgesSrv_);
    gpu.freeSlot(weightsSrv_);
    edgesSrv_ = gpu.allocSlot();
    weightsSrv_ = gpu.allocSlot();
    const D3D12_RESOURCE_FLAGS target = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear = {};
    clear.Format = kEdgesFormat;
    bool ok = gpu.createTexture(textureDesc(width, height, kEdgesFormat, target), kTarget, &clear, L"rtg smaa edges", edges_);
    clear.Format = kWeightsFormat;
    ok = ok && gpu.createTexture(textureDesc(width, height, kWeightsFormat, target), kTarget, &clear, L"rtg smaa weights", weights_);
    ok = ok && gpu.createTexture(textureDesc(width, height, colorFormat, target), D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr,
                                 L"rtg smaa output", output_);
    if (!ok) {
        RTG_LOGW("render", "SMAA work textures could not be created; the image is shown without it");
        edges_.Reset(); weights_.Reset(); output_.Reset();
        return false;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    for (D3D12MA::Allocation* t : {edges_.Get(), weights_.Get(), output_.Get()}) {
        gpu.device->CreateRenderTargetView(t->GetResource(), nullptr, rtv);
        rtv.ptr += rtvSize_;
    }
    gpu.device->CreateShaderResourceView(edges_->GetResource(), nullptr, gpu.slotCpu(edgesSrv_));
    gpu.device->CreateShaderResourceView(weights_->GetResource(), nullptr, gpu.slotCpu(weightsSrv_));
    if (colorFormat != blendFormat_ && pso_[2]) {
        gpu.retire(pso_[2]);   // may be in a list still running
        pso_[2].Reset();
    }
    blendFormat_ = colorFormat;
    width_ = width;
    height_ = height;
    return true;
}

ID3D12PipelineState* Smaa::pipeline(Gpu& gpu, int pass, DXGI_FORMAT format) {
    if (pso_[pass]) return pso_[pass].Get();
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
    d.pRootSignature = rootSig_;
    d.VS = {vs_.data(), vs_.size()};
    d.PS = {ps_[pass].data(), ps_[pass].size()};
    d.SampleMask = 0xFFFFFFFFu;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = format;
    d.SampleDesc.Count = 1;
    if (FAILED(gpu.device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso_[pass])))) {
        RTG_LOGE("render", "SMAA pipeline %d could not be created", pass);
        return nullptr;
    }
    return pso_[pass].Get();
}

void Smaa::record(ID3D12GraphicsCommandList* cmd, Gpu& gpu, UploadRing& ring, uint32_t colorSrv) {
    ID3D12Resource* edges = edges_->GetResource();
    ID3D12Resource* weights = weights_->GetResource();
    ID3D12Resource* output = output_->GetResource();
    D3D12_RESOURCE_BARRIER b[2];
    b[0] = transitionBarrier(output, D3D12_RESOURCE_STATE_COPY_SOURCE, kTarget);
    cmd->ResourceBarrier(1, b);

    ID3D12PipelineState* passes[3] = {pipeline(gpu, 0, kEdgesFormat), pipeline(gpu, 1, kWeightsFormat), pipeline(gpu, 2, blendFormat_)};
    if (!lookupsUploaded_) {
        lookupsUploaded_ = uploadLookup(cmd, ring, area_->GetResource(), areaTexBytes, AREATEX_WIDTH, AREATEX_HEIGHT, AREATEX_PITCH,
                                        DXGI_FORMAT_R8G8_UNORM) &&
                           uploadLookup(cmd, ring, search_->GetResource(), searchTexBytes, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT,
                                        SEARCHTEX_PITCH, DXGI_FORMAT_R8_UNORM);
        if (!lookupsUploaded_) ready_ = false;   // half-uploaded lookups cannot be retried safely: SMAA stays off
    }
    const D3D12_CPU_DESCRIPTOR_HANDLE rtvBase = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    const auto rtv = [&](uint32_t i) { D3D12_CPU_DESCRIPTOR_HANDLE h = rtvBase; h.ptr += size_t(i) * rtvSize_; return h; };

    ID3D12DescriptorHeap* heaps[] = {gpu.resourceHeap.Get()};
    cmd->SetDescriptorHeaps(1, heaps);
    cmd->SetGraphicsRootSignature(rootSig_);
    const D3D12_VIEWPORT viewport = {0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    const D3D12_RECT scissor = {0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    cmd->RSSetViewports(1, &viewport);
    cmd->RSSetScissorRects(1, &scissor);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const SmaaRoot root = {colorSrv, edgesSrv_, weightsSrv_, areaSrv_, searchSrv_, static_cast<float>(width_), static_cast<float>(height_), 0};
    cmd->SetGraphicsRoot32BitConstants(1, 8, &root, 0);

    const bool usable = lookupsUploaded_ && passes[0] && passes[1] && passes[2];
    const float zero[4] = {};
    const auto pass = [&](uint32_t i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE target = rtv(i);
        cmd->OMSetRenderTargets(1, &target, FALSE, nullptr);
        if (i < 2) cmd->ClearRenderTargetView(target, zero, 0, nullptr);
        cmd->SetPipelineState(passes[i]);
        cmd->DrawInstanced(3, 1, 0, 0);
    };
    if (usable) {
        pass(0);
        b[0] = transitionBarrier(edges, kTarget, kSampled);
        cmd->ResourceBarrier(1, b);
        pass(1);
        b[0] = transitionBarrier(weights, kTarget, kSampled);
        cmd->ResourceBarrier(1, b);
        pass(2);
        b[0] = transitionBarrier(edges, kSampled, kTarget);
        b[1] = transitionBarrier(weights, kSampled, kTarget);
        cmd->ResourceBarrier(2, b);
    }
    b[0] = transitionBarrier(output, kTarget, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmd->ResourceBarrier(1, b);
    usedThisFrame_ = usable;
}

}  // namespace rtg::render
