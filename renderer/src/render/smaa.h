// Stage 2.1: SMAA 1x on the finished colour image (fx.smaa). Three full-screen passes:
// edges, blend weights, blend. See shaders/smaa.hlsli for where the algorithm comes from.
#pragma once
#include "render/gpu.h"
#include <vector>

namespace rtg::render {

class Smaa {
public:
    // Shaders and the two lookup textures. False = not available (logged); the image is then shown as drawn.
    bool init(Gpu& gpu, ID3D12RootSignature* rootSig);
    void shutdown(Gpu& gpu);
    // Work textures for this size; colorSrvFormat is the colour target's format.
    bool resize(Gpu& gpu, uint32_t width, uint32_t height, DXGI_FORMAT colorFormat);
    bool ready() const { return ready_ && output_; }
    // The shared targets were remade: the output may still be read by the shell's copy queue, so it is
    // handed to the shell to keep alive and a new one is made at the next resize().
    void dropOutput();

    // 'color' must be in PIXEL_SHADER_RESOURCE with colorSrv pointing at it. Leaves output() in
    // COPY_SOURCE, which is also where it rests between frames.
    void record(ID3D12GraphicsCommandList* cmd, Gpu& gpu, UploadRing& ring, uint32_t colorSrv);
    ID3D12Resource* output() const { return output_ ? output_->GetResource() : nullptr; }
    // False when the last record() could not run the passes: output() then holds nothing to show.
    bool wroteOutput() const { return usedThisFrame_; }

private:
    ID3D12PipelineState* pipeline(Gpu& gpu, int pass, DXGI_FORMAT format);
    ID3D12RootSignature* rootSig_ = nullptr;
    std::vector<uint8_t> vs_, ps_[3];
    ComPtr<ID3D12PipelineState> pso_[3];
    DXGI_FORMAT blendFormat_ = DXGI_FORMAT_UNKNOWN;
    ComPtr<D3D12MA::Allocation> area_, search_, edges_, weights_, output_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    uint32_t areaSrv_ = kNone, searchSrv_ = kNone, edgesSrv_ = kNone, weightsSrv_ = kNone;
    uint32_t width_ = 0, height_ = 0, rtvSize_ = 0;
    bool lookupsUploaded_ = false, ready_ = false, usedThisFrame_ = false;
};

}  // namespace rtg::render
