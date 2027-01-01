// The D3D11/DXGI methods the hooks cover, and where each sits in its vtable.
// Slots come from the SDK's own C vtable structs (vtable_slots.cpp) so none is counted by hand.
#pragma once

// X(name): ID3D11DeviceContext methods.
#define RTG_CTX_METHODS(X) \
    X(Draw) X(DrawIndexed) X(DrawInstanced) X(DrawIndexedInstanced) X(DrawAuto) \
    X(DrawIndexedInstancedIndirect) X(DrawInstancedIndirect) X(Dispatch) X(DispatchIndirect) \
    X(Map) X(Unmap) X(UpdateSubresource) \
    X(VSSetShader) X(PSSetShader) X(GSSetShader) X(HSSetShader) X(DSSetShader) \
    X(VSSetConstantBuffers) X(PSSetConstantBuffers) X(GSSetConstantBuffers) \
    X(VSSetShaderResources) X(PSSetShaderResources) X(GSSetShaderResources) \
    X(IASetVertexBuffers) X(IASetIndexBuffer) X(IASetInputLayout) X(IASetPrimitiveTopology) \
    X(OMSetRenderTargets) X(OMSetRenderTargetsAndUnorderedAccessViews) X(OMSetBlendState) X(OMSetDepthStencilState) \
    X(RSSetState) X(RSSetViewports) X(ClearRenderTargetView) X(ClearDepthStencilView) \
    X(Begin) X(End) X(GetData) X(CopyResource) X(CopySubresourceRegion) X(ResolveSubresource) \
    X(ExecuteCommandList) X(FinishCommandList) X(ClearState)

// X(name): ID3D11Device methods.
#define RTG_DEV_METHODS(X) \
    X(CreateBuffer) X(CreateTexture2D) X(CreateTexture3D) \
    X(CreateShaderResourceView) X(CreateRenderTargetView) X(CreateDepthStencilView) \
    X(CreateInputLayout) X(CreateVertexShader) X(CreatePixelShader) X(CreateGeometryShader) \
    X(CreateHullShader) X(CreateDomainShader) \
    X(CreateBlendState) X(CreateDepthStencilState) X(CreateRasterizerState) \
    X(CreateQuery) X(CreatePredicate) X(CreateDeferredContext)

namespace rtg::hook::slots {
#define X(name) extern const unsigned ctx_##name;
RTG_CTX_METHODS(X)
#undef X
#define X(name) extern const unsigned dev_##name;
RTG_DEV_METHODS(X)
#undef X
extern const unsigned sc_Present, sc_ResizeBuffers, sc_Present1;
// Number of entries in each interface's vtable, for the shared-address check at install.
extern const unsigned ctx_count, ctx1_count, dev_count, sc_count, sc1_count;
}  // namespace rtg::hook::slots
