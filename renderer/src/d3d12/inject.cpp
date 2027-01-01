// Cut-over injection: the new image, colour and depth, drawn into Arma's own colour and depth targets
// just before the first 3D pass Arma still draws itself, so its sky, water, clouds and effects land on
// top with working depth tests.
//
// One full-screen D3D11 draw does it. A draw (not a copy) because Arma's depth target is a depth
// format our R32_FLOAT copy cannot be copied into, its 3D resolution may differ from the interface's,
// and its colour target at this point may be a different format from the back buffer.
//
// What this cannot know without probe data, and therefore assumes (see docs/TESTING_B.md):
//   - Arma's depth buffer at this point uses the projection the camera finder recovered. Our depth
//     was drawn with that same matrix, so range and direction match if that holds.
//   - A floating-point colour target holds linear light. Our image is display-referred, so it is
//     decoded to linear; Arma's exposure and tone curve are not undone.
// Arma's targets are only held in local ComPtrs for the length of the call.
#include "d3d12/interop.h"
#include "d3d12/shell_internal.h"
#include "capture/frame_data.h"
#include "capture/recorder.h"
#include "core/config.h"
#include "core/log.h"
#include "cutover/policy.h"
#include "viewmodes/view_state.h"

#include <windows.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <cstring>
#include <memory>

using Microsoft::WRL::ComPtr;

namespace rtg::interop::detail {
namespace {

const char kShaderSource[] = R"(
Texture2D<float4> gColor : register(t0);
Texture2D<float> gDepth : register(t1);
SamplerState gLinear : register(s0);
SamplerState gPoint : register(s1);
cbuffer Params : register(b0) {
    float gFarDepth;     // the value our depth was cleared to: nothing was drawn there
    float gTransfer;     // 0 as is, 1 display-referred to linear, 2 linear to display-referred
    float2 gToArma;      // Arma's depth = ours * x + y
    float2 gDepthSlack;  // x: how far outside 0..1 a converted depth may land through rounding
    float2 gPad;
};
struct VsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VsOut vsMain(uint id : SV_VertexID) {
    VsOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
struct PsOut { float4 color : SV_Target0; float depth : SV_Depth; };
PsOut psMain(VsOut i) {
    PsOut o;
    const float ours = gDepth.SampleLevel(gPoint, i.uv, 0);
    // Where we drew nothing, Arma's target keeps what it has (its sky comes later).
    if (ours == gFarDepth) discard;
    // Anything that converts to outside Arma's own depth range is beyond its near or far plane: Arma
    // would not have drawn it, so neither do we (the far plane is the server's view distance).
    const float arma = ours * gToArma.x + gToArma.y;
    if (arma < -gDepthSlack.x || arma > 1.0 + gDepthSlack.x) discard;
    o.depth = saturate(arma);
    float4 c = gColor.SampleLevel(gLinear, i.uv, 0);
    float3 x = max(c.rgb, 0);
    if (gTransfer == 1) c.rgb = lerp(x / 12.92, pow((x + 0.055) / 1.055, 2.4), step(0.04045, x));
    else if (gTransfer == 2) c.rgb = lerp(x * 12.92, 1.055 * pow(x, 1.0 / 2.4) - 0.055, step(0.0031308, x));
    o.color = float4(c.rgb, 1);
    return o;
}
)";

struct Params { float farDepth, transfer, toArma[2], depthSlack[2], pad[2]; };

// Our own objects on Arma's device; nothing of Arma's.
struct Objects {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> linear, point;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> nearerOrEqual[2];   // [reversedZ]
    ComPtr<ID3D11Buffer> params;
    bool tried = false, ok = false;
};
std::unique_ptr<Objects> g_objects;
const char* g_lastRefusal = nullptr;
bool g_loggedAccepted = false;

bool refuse(const char* why) {
    countInjectRefused();
    if (why != g_lastRefusal) {   // static strings: logged when the reason changes, not every frame
        g_lastRefusal = why;
        g_loggedAccepted = false;
        RTG_LOGW("inject", "new image not put under Arma's remaining passes: %s", why);
    }
    return false;
}

bool compile(const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShaderSource, sizeof(kShaderSource) - 1, "rtg_inject", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &errors);
    if (FAILED(hr)) {
        RTG_LOGE("inject", "%s did not compile: %s", entry, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "no message");
        return false;
    }
    return true;
}

bool ensureObjects() {
    if (!g_objects) g_objects = std::make_unique<Objects>();
    Objects& o = *g_objects;
    if (o.tried) return o.ok;
    o.tried = true;
    ID3D11Device* dev = device11();
    ComPtr<ID3DBlob> vs, ps;
    if (!compile("vsMain", "vs_5_0", vs) || !compile("psMain", "ps_5_0", ps)) return false;
    if (FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &o.vs)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &o.ps))) return false;

    D3D11_SAMPLER_DESC sd = {};
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    if (FAILED(dev->CreateSamplerState(&sd, &o.linear))) return false;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;   // depth must never be blended between surfaces
    if (FAILED(dev->CreateSamplerState(&sd, &o.point))) return false;

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;      // the triangle sits on the near plane in either depth direction
    rd.ScissorEnable = FALSE;        // so Arma's scissor rectangles need not be touched
    if (FAILED(dev->CreateRasterizerState(&rd, &o.raster))) return false;

    // Only the first colour target is written; any others Arma has bound are left alone.
    D3D11_BLEND_DESC bd = {};
    bd.IndependentBlendEnable = TRUE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bd, &o.blend))) return false;

    // A depth-tested merge: whatever Arma already drew nearer stays. Stencil is not touched.
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(dev->CreateDepthStencilState(&dd, &o.nearerOrEqual[0]))) return false;
    dd.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    if (FAILED(dev->CreateDepthStencilState(&dd, &o.nearerOrEqual[1]))) return false;

    D3D11_BUFFER_DESC cb = {};
    cb.ByteWidth = sizeof(Params);
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cb, nullptr, &o.params))) return false;
    o.ok = true;
    return true;
}

bool isSrgb(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

// 0 = not a colour target we write; 1 = holds display-referred values; 2 = holds (or encodes from) linear light.
int targetColorKind(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM:
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            return 1;
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R11G11B10_FLOAT: case DXGI_FORMAT_R32G32B32A32_FLOAT:
            return 2;
        default:
            return 0;
    }
}

// Everything the draw changes on Arma's context. The hooks are bypassed during the call, so Arma's
// state as the hooks remember it stays true only if all of it is put back.
struct SavedState {
    ComPtr<ID3D11InputLayout> layout;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11HullShader> hs;
    ComPtr<ID3D11DomainShader> ds;
    ComPtr<ID3D11RasterizerState> raster;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ComPtr<ID3D11BlendState> blend;
    FLOAT blendFactor[4] = {};
    UINT sampleMask = 0;
    ComPtr<ID3D11DepthStencilState> depthState;
    UINT stencilRef = 0;
    ComPtr<ID3D11ShaderResourceView> srv[2];
    ComPtr<ID3D11SamplerState> sampler[2];
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11Predicate> predicate;
    BOOL predicateValue = FALSE;

    // Arma does not use shader class instances (dynamic linking), so none are saved.
    void save(ID3D11DeviceContext* c) {
        c->IAGetInputLayout(&layout);
        c->IAGetPrimitiveTopology(&topology);
        c->VSGetShader(&vs, nullptr, nullptr);
        c->PSGetShader(&ps, nullptr, nullptr);
        c->GSGetShader(&gs, nullptr, nullptr);
        c->HSGetShader(&hs, nullptr, nullptr);
        c->DSGetShader(&ds, nullptr, nullptr);
        c->RSGetState(&raster);
        c->RSGetViewports(&viewportCount, viewports);
        c->OMGetBlendState(&blend, blendFactor, &sampleMask);
        c->OMGetDepthStencilState(&depthState, &stencilRef);
        c->PSGetShaderResources(0, 2, srv[0].GetAddressOf());
        c->PSGetSamplers(0, 2, sampler[0].GetAddressOf());
        c->PSGetConstantBuffers(0, 1, &cb);
        c->GetPredication(&predicate, &predicateValue);
    }
    void restore(ID3D11DeviceContext* c) {
        c->IASetInputLayout(layout.Get());
        c->IASetPrimitiveTopology(topology);
        c->VSSetShader(vs.Get(), nullptr, 0);
        c->PSSetShader(ps.Get(), nullptr, 0);
        c->GSSetShader(gs.Get(), nullptr, 0);
        c->HSSetShader(hs.Get(), nullptr, 0);
        c->DSSetShader(ds.Get(), nullptr, 0);
        c->RSSetState(raster.Get());
        c->RSSetViewports(viewportCount, viewports);
        c->OMSetBlendState(blend.Get(), blendFactor, sampleMask);
        c->OMSetDepthStencilState(depthState.Get(), stencilRef);
        ID3D11ShaderResourceView* views[2] = {srv[0].Get(), srv[1].Get()};
        c->PSSetShaderResources(0, 2, views);
        ID3D11SamplerState* samplers[2] = {sampler[0].Get(), sampler[1].Get()};
        c->PSSetSamplers(0, 2, samplers);
        ID3D11Buffer* buffers[1] = {cb.Get()};
        c->PSSetConstantBuffers(0, 1, buffers);
        c->SetPredication(predicate.Get(), predicateValue);
    }
};

}  // namespace

void releaseInjectObjects() {
    g_objects.reset();
    // A later init (next mission) starts from nothing, on what may be another device.
    g_lastRefusal = nullptr;
    g_loggedAccepted = false;
}

bool injectBody(ID3D11DeviceContext* ctx, uint64_t recordingFrame, PassKind next) {
    // Off unless the player's settings and the cut-over owner both say so. Standing down is not a
    // refusal: nothing is counted or logged (F11 on the original image is the player's choice).
    if (!settings().enabled || !runtimeFlags().newImage.load() || !settings().cutOver || !cutover::enabled()) return false;
    if (ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return refuse("called on a deferred context");
    ComPtr<ID3D11DeviceContext4> ctx4;
    if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx4)))) return refuse("this Windows has no shared fences on Direct3D 11");
    const std::shared_ptr<const FrameSnapshot> snapshot = frameExchange().latest();
    if (!snapshot || !rendererHandles(*snapshot)) return refuse("this view is not handled by the new renderer");

    // The targets Arma's next pass is about to draw into.
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ctx->OMGetRenderTargets(1, &rtv, &dsv);
    if (!rtv || !dsv) return refuse("Arma has no colour target or no depth target bound at this point");
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rtv->GetDesc(&rd);
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {};
    dsv->GetDesc(&dd);
    const bool flat = (rd.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D && rd.Texture2D.MipSlice == 0 &&
                       dd.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2D && dd.Texture2D.MipSlice == 0) ||
                      (rd.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DMS && dd.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2DMS);
    if (!flat) return refuse("Arma's targets at this point are not plain 2D textures");
    if (dd.Flags & D3D11_DSV_READ_ONLY_DEPTH) return refuse("Arma's depth target is bound read-only at this point");
    const int colorKind = targetColorKind(rd.Format);
    if (colorKind == 0) return refuse("Arma's colour target at this point has a format the new image cannot be written to");
    if (dd.Format != DXGI_FORMAT_D32_FLOAT && dd.Format != DXGI_FORMAT_D32_FLOAT_S8X24_UINT &&
        dd.Format != DXGI_FORMAT_D24_UNORM_S8_UINT && dd.Format != DXGI_FORMAT_D16_UNORM)
        return refuse("Arma's depth target has an unknown format");
    ComPtr<ID3D11Resource> colorResource;
    rtv->GetResource(&colorResource);
    ComPtr<ID3D11Texture2D> colorTexture;
    if (!colorResource || FAILED(colorResource.As(&colorTexture))) return refuse("Arma's colour target is not a 2D texture");
    // Picture-in-picture and reflection targets are Arma's own business.
    if (!capture::isMainViewTarget(colorResource.Get())) return refuse("Arma's colour target at this point is not the main view");
    D3D11_TEXTURE2D_DESC td = {};
    colorTexture->GetDesc(&td);

    if (!ensureObjects()) return refuse("the injection shaders or states could not be created");
    Objects& o = *g_objects;

    InjectSource source;
    const char* whyNot = nullptr;
    if (!beginInject(recordingFrame, source, whyNot)) return refuse(whyNot);
    // From here the reservation must be released with endInject on every path.

    // Arma's 3D resolution may differ from the interface's (its sampling setting), but the shape is
    // the same. A different shape is another view (picture-in-picture, a reflection): not ours.
    const double shape = static_cast<double>(td.Width) * source.height / (static_cast<double>(td.Height) * source.width);
    ComPtr<ID3D11ShaderResourceView> colorView, depthView;
    const char* failure = nullptr;
    if (td.Width == 0 || td.Height == 0 || std::fabs(shape - 1.0) > 0.01) {
        failure = "Arma's target at this point is not the main view (different shape)";
    } else if (FAILED(device11()->CreateShaderResourceView(source.color.Get(), nullptr, &colorView)) ||
               FAILED(device11()->CreateShaderResourceView(source.depth.Get(), nullptr, &depthView))) {
        failure = "the shared textures could not be read on Direct3D 11";
    }
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (!failure && FAILED(ctx->Map(o.params.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) failure = "the parameter buffer could not be written";
    if (failure) {
        endInject(ctx4.Get(), source, recordingFrame, false);
        return refuse(failure);
    }
    Params params = {};
    params.farDepth = source.reversedZ ? 0.0f : 1.0f;
    params.toArma[0] = source.depthScale;
    params.toArma[1] = source.depthBias;
    params.depthSlack[0] = 1e-5f;
    const bool sourceLinear = isSrgb(static_cast<DXGI_FORMAT>(source.colorFormat));   // the view decodes it when sampled
    const bool targetLinear = colorKind == 2;
    params.transfer = sourceLinear == targetLinear ? 0.0f : (targetLinear ? 1.0f : 2.0f);
    std::memcpy(mapped.pData, &params, sizeof(params));
    ctx->Unmap(o.params.Get(), 0);

    SavedState saved;
    saved.save(ctx);

    D3D11_VIEWPORT viewport = {0.0f, 0.0f, static_cast<float>(td.Width), static_cast<float>(td.Height), 0.0f, 1.0f};
    const FLOAT noFactor[4] = {};
    ID3D11ShaderResourceView* views[2] = {colorView.Get(), depthView.Get()};
    ID3D11SamplerState* samplers[2] = {o.linear.Get(), o.point.Get()};
    ID3D11Buffer* buffers[1] = {o.params.Get()};
    ctx->SetPredication(nullptr, FALSE);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(o.vs.Get(), nullptr, 0);
    ctx->PSSetShader(o.ps.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->RSSetState(o.raster.Get());
    ctx->RSSetViewports(1, &viewport);
    ctx->OMSetBlendState(o.blend.Get(), noFactor, 0xFFFFFFFFu);
    ctx->OMSetDepthStencilState(o.nearerOrEqual[source.armaReversedZ ? 1 : 0].Get(), 0);
    ctx->PSSetShaderResources(0, 2, views);
    ctx->PSSetSamplers(0, 2, samplers);
    ctx->PSSetConstantBuffers(0, 1, buffers);

    waitForImage(ctx4.Get(), source);
    ctx->Draw(3, 0);

    saved.restore(ctx);
    endInject(ctx4.Get(), source, recordingFrame, true);

    if (!g_loggedAccepted) {
        g_loggedAccepted = true;
        g_lastRefusal = nullptr;
        RTG_LOGI("inject", "new image goes under Arma's passes from kind %d on: target %ux%u format %u (%s), %u samples, depth format %u, "
                           "our image %ux%u, depth %s",
                 static_cast<int>(next), td.Width, td.Height, static_cast<unsigned>(rd.Format),
                 targetLinear ? "taken as linear light" : "taken as display-referred", td.SampleDesc.Count,
                 static_cast<unsigned>(dd.Format), source.width, source.height, source.reversedZ ? "reversed" : "forward");
    }
    return true;
}

}  // namespace rtg::interop::detail
