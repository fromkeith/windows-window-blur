#include "gfx.h"

#include <windows.graphics.directx.direct3d11.interop.h>

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common.h"

using Microsoft::WRL::ComPtr;

namespace sb {

namespace {

// All shaders share one constant buffer layout (80 bytes).
struct alignas(16) GlassConstants {
    float rect[4];   // down: offX, offY, paneW, paneH | composite: paneW, paneH, radiusPx, dpiScale
    float blur[4];   // step UV x/y, sigma (quarter-res texels), spare
    float tint[4];   // rgb, alpha
    float look[4];   // brightnessAdd, accentOn, hover, rimStrength
    float fx[4];     // noiseStrength, accentAlpha, spare, spare
    float raw[4];    // composite: captureW, captureH, offsetX, offsetY (for the unblurred peek lens)
    float peek[4];   // composite: centreX, centreY (pane px), radiusPx, enabled
};
static_assert(sizeof(GlassConstants) == 112, "constant buffer layout");

const char* const kGlassHlsl = R"HLSL(
cbuffer GlassCB : register(b0) {
    float4 gRect;
    float4 gBlur;
    float4 gTint;
    float4 gLook;
    float4 gFx;
    float4 gRaw;
    float4 gPeek;
};

Texture2D srcTex : register(t0);
Texture2D rawTex : register(t1);
SamplerState linClamp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSFull(uint id : SV_VertexID) {
    VSOut o;
    float2 p = float2((id << 1) & 2, id & 2);
    o.uv = p;
    o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    return o;
}

// 4x4 box downsample of the captured monitor region into a quarter-res target.
// pos.xy is in quarter-res pixels; its center corresponds to full-res pixel
// (pos.x * 4.0, pos.y * 4.0). Four bilinear taps cover the 4x4 block.
float4 PSDownsample(VSOut i) : SV_Target {
    float2 paneSize = gRect.zw;
    float2 center = i.pos.xy * 4.0;
    float3 acc = 0.0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 off = float2((k & 1) ? 1.0 : -1.0, (k & 2) ? 1.0 : -1.0);
        float2 local = clamp(center + off, float2(0.5, 0.5), paneSize - 0.5);
        float2 cuv = (gRect.xy + local) * gBlur.xy;
        acc += srcTex.Sample(linClamp, cuv).rgb;
    }
    return float4(acc * 0.25, 1.0);
}

// Separable horizontal Gaussian pass at quarter resolution.
float4 PSBlurH(VSOut i) : SV_Target {
    float2 stepUV = gBlur.xy;
    float sigma = max(gBlur.z, 0.25);
    float inv2s2 = 0.5 / (sigma * sigma);
    float3 acc = 0.0;
    float wsum = 0.0;
    [loop] for (int k = -32; k <= 32; ++k) {
        float x = (float)k;
        float w = exp(-x * x * inv2s2);
        acc += srcTex.Sample(linClamp, i.uv + stepUV * x).rgb * w;
        wsum += w;
    }
    return float4(acc / wsum, 1.0);
}

// Vertical Gaussian upsample + glass tint, grain, rounded corners, rim and
// optional accent outline, written premultiplied for DirectComposition.
float4 PSComposite(VSOut i) : SV_Target {
    float2 size = gRect.xy;
    float2 px = i.pos.xy;
    float2 uv = px / size;
    float dpi = max(gRect.w, 1.0);

    float2 stepUV = gBlur.xy;
    float sigma = max(gBlur.z, 0.25);
    float inv2s2 = 0.5 / (sigma * sigma);
    float3 acc = 0.0;
    float wsum = 0.0;
    [loop] for (int k = -32; k <= 32; ++k) {
        float x = (float)k;
        float w = exp(-x * x * inv2s2);
        acc += srcTex.Sample(linClamp, uv + stepUV * x).rgb * w;
        wsum += w;
    }
    float3 col = acc / wsum;

    // Tint and brightness.
    col = lerp(col, gTint.rgb, saturate(gTint.a));
    col += gLook.x;

    // Fine static grain, gives the frosted surface a little tooth.
    float n = frac(sin(dot(px + float2(13.0, 47.0), float2(12.9898, 78.233))) * 43758.5453);
    col += (n - 0.5) * gFx.x;

    // Peek lens: inside a soft circle around the pointer show the untouched,
    // full-resolution capture instead of the blurred/tinted glass.
    if (gPeek.w > 0.5) {
        float lensRadius = max(gPeek.z, 0.0);
        float lensSoft = max(1.5, 7.0 * dpi);
        float2 rawUV = (gRaw.zw + px) / max(gRaw.xy, float2(1.0, 1.0));
        float3 rawCol = rawTex.Sample(linClamp, rawUV).rgb;
        float d = distance(px, gPeek.xy);
        float lens = 1.0 - smoothstep(lensRadius - lensSoft, lensRadius + lensSoft, d);
        col = lerp(col, rawCol, lens);
        float ringW = max(1.5, 1.6 * dpi);
        float ring = 1.0 - smoothstep(0.0, ringW, abs(d - lensRadius));
        col = lerp(col, float3(0.88, 0.95, 1.0), saturate(ring) * 0.42);
    }

    // Rounded-rect signed distance in pixels (negative inside).
    float radius = clamp(gRect.z, 0.0, min(size.x, size.y) * 0.5);
    float2 halfSize = size * 0.5;
    float2 p = clamp(px, float2(0.5, 0.5), size - 0.5);
    float2 q = abs(p - halfSize) - (halfSize - radius);
    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float coverage = 1.0 - smoothstep(-0.75, 0.75, dist);

    // Inner rim, lit from above, plus soft shading at the bottom for depth.
    float rimW = max(1.0, 1.15 * dpi);
    float rimMask = saturate(1.0 + dist / rimW);
    float vertical = 1.0 - uv.y;
    float rimLight = (0.06 + 0.26 * vertical * vertical) * gLook.w;
    col = lerp(col, float3(1.0, 1.0, 1.0), saturate(rimMask * rimLight));

    float shadeW = rimW * 4.5;
    float shadeMask = saturate(1.0 + dist / shadeW);
    col *= 1.0 - shadeMask * uv.y * 0.15 * saturate(gLook.w);

    // Accent outline while panes are adjustable.
    float accentW = max(1.5, 1.9 * dpi);
    float accentOuter = 1.0 - smoothstep(-0.75, 0.75, dist);
    float accentInner = smoothstep(-0.75, 0.75, dist + accentW);
    float accentBand = accentOuter * accentInner;
    float accentAlpha = saturate((gFx.y + gLook.z * 0.24) * gLook.y * accentBand);
    col = lerp(col, float3(0.40, 0.76, 1.0), accentAlpha);

    col = saturate(col);
    return float4(col * coverage, coverage);
}
)HLSL";

bool CompileShader(const char* entry, const char* target, ComPtr<ID3DBlob>& blob, std::wstring& error) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kGlassHlsl, std::strlen(kGlassHlsl), "ScreenBlurGlass", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob.GetAddressOf(), errors.GetAddressOf());
    if (FAILED(hr)) {
        std::wstring detail;
        if (errors && errors->GetBufferPointer() && errors->GetBufferSize() > 0) {
            const char* text = static_cast<const char*>(errors->GetBufferPointer());
            detail.assign(text, text + errors->GetBufferSize());
            while (!detail.empty() && (detail.back() == L'\n' || detail.back() == L'\r' || detail.back() == L'\0')) {
                detail.pop_back();
            }
        }
        error = Format(L"Shader compilation failed for %hs (%hs): 0x%08lX\n%ls", entry, target,
                       static_cast<unsigned long>(hr), detail.c_str());
        return false;
    }
    return true;
}

std::wstring HrError(const wchar_t* what, HRESULT hr) {
    return Format(L"%ls failed (0x%08lX).", what, static_cast<unsigned long>(hr));
}

bool SaveTextureBmp(GraphicsDevice& gpu, ID3D11Texture2D* texture, UINT width, UINT height, const std::wstring& path);

}  // namespace

// ---------------------------------------------------------------------------
// GraphicsDevice
// ---------------------------------------------------------------------------

bool GraphicsDevice::Initialize(std::wstring& error) {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL level{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                                   device_.GetAddressOf(), &level, context_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"D3D11CreateDevice", hr) + L" A Direct3D 11 GPU is required.";
        return false;
    }

    hr = device_.As(&dxgiDevice_);
    if (FAILED(hr)) {
        error = HrError(L"Querying IDXGIDevice", hr);
        return false;
    }

    try {
        winrt::com_ptr<IInspectable> inspectable;
        hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice_.Get(), inspectable.put());
        if (FAILED(hr)) {
            error = HrError(L"CreateDirect3D11DeviceFromDXGIDevice", hr);
            return false;
        }
        rtDevice_ = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
    } catch (const winrt::hresult_error& e) {
        error = Format(L"Could not create the WinRT Direct3D device: %ls (0x%08lX)", e.message().c_str(),
                       static_cast<unsigned long>(e.code().value));
        return false;
    }

    ComPtr<ID3DBlob> vsBlob, downBlob, blurBlob, compositeBlob;
    if (!CompileShader("VSFull", "vs_5_0", vsBlob, error) ||
        !CompileShader("PSDownsample", "ps_5_0", downBlob, error) ||
        !CompileShader("PSBlurH", "ps_5_0", blurBlob, error) ||
        !CompileShader("PSComposite", "ps_5_0", compositeBlob, error)) {
        return false;
    }

    if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vsFull_.GetAddressOf())) ||
        FAILED(device_->CreatePixelShader(downBlob->GetBufferPointer(), downBlob->GetBufferSize(), nullptr, psDown_.GetAddressOf())) ||
        FAILED(device_->CreatePixelShader(blurBlob->GetBufferPointer(), blurBlob->GetBufferSize(), nullptr, psBlur_.GetAddressOf())) ||
        FAILED(device_->CreatePixelShader(compositeBlob->GetBufferPointer(), compositeBlob->GetBufferSize(), nullptr, psComposite_.GetAddressOf()))) {
        error = L"Failed to create shader objects.";
        return false;
    }

    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device_->CreateSamplerState(&samplerDesc, sampler_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"CreateSamplerState", hr);
        return false;
    }

    D3D11_BUFFER_DESC bufferDesc{};
    bufferDesc.ByteWidth = sizeof(GlassConstants);
    bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
    bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&bufferDesc, nullptr, cb_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"CreateBuffer(constants)", hr);
        return false;
    }

    Log("gfx: device initialized (feature level 0x%x)", static_cast<unsigned>(level));
    return true;
}

void GraphicsDevice::Release() {
    cb_.Reset();
    sampler_.Reset();
    psComposite_.Reset();
    psBlur_.Reset();
    psDown_.Reset();
    vsFull_.Reset();
    rtDevice_ = nullptr;
    dxgiDevice_.Reset();
    context_.Reset();
    device_.Reset();
}

// ---------------------------------------------------------------------------
// GlassRenderer
// ---------------------------------------------------------------------------

GlassRenderer::~GlassRenderer() {
    Release();
}

bool GlassRenderer::Initialize(GraphicsDevice& gpu, HWND hwnd, UINT width, UINT height, std::wstring& error) {
    gpu_ = &gpu;
    hwnd_ = hwnd;
    width_ = std::max(1u, width);
    height_ = std::max(1u, height);

    ComPtr<IDXGIAdapter> adapter;
    HRESULT hr = gpu.DxgiDevice()->GetAdapter(adapter.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"IDXGIDevice::GetAdapter", hr);
        return false;
    }
    ComPtr<IDXGIFactory2> factory;
    hr = adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) {
        error = HrError(L"IDXGIAdapter::GetParent(IDXGIFactory2)", hr);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width_;
    desc.Height = height_;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    hr = factory->CreateSwapChainForComposition(gpu.Device(), &desc, nullptr, swapChain_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"CreateSwapChainForComposition", hr);
        return false;
    }

    hr = DCompositionCreateDevice(gpu.DxgiDevice(), IID_PPV_ARGS(dcompDevice_.GetAddressOf()));
    if (FAILED(hr)) {
        error = HrError(L"DCompositionCreateDevice", hr);
        return false;
    }
    hr = dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, dcompTarget_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"IDCompositionDevice::CreateTargetForHwnd", hr);
        return false;
    }
    hr = dcompDevice_->CreateVisual(dcompVisual_.GetAddressOf());
    if (FAILED(hr)) {
        error = HrError(L"IDCompositionDevice::CreateVisual", hr);
        return false;
    }
    hr = dcompVisual_->SetContent(swapChain_.Get());
    if (FAILED(hr)) {
        error = HrError(L"IDCompositionVisual::SetContent", hr);
        return false;
    }
    hr = dcompTarget_->SetRoot(dcompVisual_.Get());
    if (FAILED(hr)) {
        error = HrError(L"IDCompositionTarget::SetRoot", hr);
        return false;
    }
    hr = dcompDevice_->Commit();
    if (FAILED(hr)) {
        error = HrError(L"IDCompositionDevice::Commit", hr);
        return false;
    }

    if (!CreateBackBuffer(&error) || !CreateIntermediateTargets(&error)) {
        Release();
        return false;
    }
    return true;
}

bool GlassRenderer::CreateBackBuffer(std::wstring* error) {
    if (!swapChain_ || !gpu_) {
        return false;
    }
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(backBuffer_.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        if (error) *error = HrError(L"IDXGISwapChain::GetBuffer", hr);
        return false;
    }
    hr = gpu_->Device()->CreateRenderTargetView(backBuffer_.Get(), nullptr, backRtv_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        if (error) *error = HrError(L"CreateRenderTargetView(back buffer)", hr);
        return false;
    }
    return true;
}

bool GlassRenderer::CreateIntermediateTargets(std::wstring* error) {
    texA_.Reset();
    texB_.Reset();
    srvA_.Reset();
    srvB_.Reset();
    rtvA_.Reset();
    rtvB_.Reset();

    qWidth_ = std::max(1u, (width_ + 3u) / 4u);
    qHeight_ = std::max(1u, (height_ + 3u) / 4u);

    auto makeTarget = [&](UINT w, UINT h, ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11ShaderResourceView>& srv,
                          ComPtr<ID3D11RenderTargetView>& rtv) -> HRESULT {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        HRESULT hr = gpu_->Device()->CreateTexture2D(&td, nullptr, tex.GetAddressOf());
        if (FAILED(hr)) return hr;
        hr = gpu_->Device()->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
        if (FAILED(hr)) return hr;
        return gpu_->Device()->CreateRenderTargetView(tex.Get(), nullptr, rtv.GetAddressOf());
    };

    HRESULT hr = makeTarget(qWidth_, qHeight_, texA_, srvA_, rtvA_);
    if (SUCCEEDED(hr)) {
        hr = makeTarget(qWidth_, qHeight_, texB_, srvB_, rtvB_);
    }
    if (FAILED(hr)) {
        if (error) *error = HrError(L"Creating blur render targets", hr);
        return false;
    }
    return true;
}

void GlassRenderer::UnbindPipeline() {
    if (!gpu_) return;
    ID3D11RenderTargetView* nullRtv = nullptr;
    ID3D11ShaderResourceView* nullSrv = nullptr;
    gpu_->Context()->OMSetRenderTargets(1, &nullRtv, nullptr);
    gpu_->Context()->PSSetShaderResources(0, 1, &nullSrv);
}

void GlassRenderer::Release() {
    if (gpu_ && gpu_->Context()) {
        UnbindPipeline();
    }
    rtvA_.Reset();
    rtvB_.Reset();
    srvA_.Reset();
    srvB_.Reset();
    texA_.Reset();
    texB_.Reset();
    backRtv_.Reset();
    backBuffer_.Reset();
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    swapChain_.Reset();
    hwnd_ = nullptr;
    gpu_ = nullptr;
    width_ = height_ = 0;
    qWidth_ = qHeight_ = 0;
}

bool GlassRenderer::Resize(UINT width, UINT height, std::wstring* error) {
    width = std::max(1u, width);
    height = std::max(1u, height);
    if (width == width_ && height == height_) {
        return true;
    }
    if (!swapChain_ || !gpu_) {
        return false;
    }

    UnbindPipeline();
    backRtv_.Reset();
    backBuffer_.Reset();
    texA_.Reset();
    texB_.Reset();
    srvA_.Reset();
    srvB_.Reset();
    rtvA_.Reset();
    rtvB_.Reset();

    const UINT oldWidth = width_;
    const UINT oldHeight = height_;
    HRESULT hr = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        if (error) *error = HrError(L"IDXGISwapChain::ResizeBuffers", hr);
        Log("gfx: ResizeBuffers(%u x %u) failed: 0x%08lx", width, height, static_cast<unsigned long>(hr));
        width_ = oldWidth;
        height_ = oldHeight;
        CreateBackBuffer(nullptr);
        CreateIntermediateTargets(nullptr);
        return false;
    }

    width_ = width;
    height_ = height;
    gpu_->Context()->Flush();
    if (!CreateBackBuffer(error) || !CreateIntermediateTargets(error)) {
        return false;
    }
    return true;
}

void GlassRenderer::Render(const RenderParams& params, const CaptureView* capture, const std::wstring& snapshotBmpPath) {
    if (!gpu_ || !swapChain_ || !rtvA_ || !rtvB_ || width_ == 0 || height_ == 0) {
        return;
    }
    // Flip-model swap chains rotate their back buffers on Present, so the
    // render target must be re-acquired for every frame.
    if (!backRtv_ || !backBuffer_) {
        if (!CreateBackBuffer(nullptr)) {
            return;
        }
    }

    ID3D11DeviceContext* ctx = gpu_->Context();
    const StyleInfo& style = params.style ? *params.style : StyleInfoFor(GlassStyle::Smoke);
    const float dpiScale = std::max(params.dpiScale, 0.5f);
    const float sigmaQ = std::max(0.35f, static_cast<float>(std::clamp(params.blurDip, kMinBlurDip, kMaxBlurDip)) * dpiScale / 4.0f);

    auto upload = [&](const GlassConstants& c) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(ctx->Map(gpu_->ConstantBuffer(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) && mapped.pData) {
            std::memcpy(mapped.pData, &c, sizeof(c));
            ctx->Unmap(gpu_->ConstantBuffer(), 0);
        }
    };

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(gpu_->VertexShader(), nullptr, 0);
    {
        ID3D11SamplerState* sampler = gpu_->Sampler();
        ID3D11Buffer* cb = gpu_->ConstantBuffer();
        ctx->PSSetSamplers(0, 1, &sampler);
        ctx->PSSetConstantBuffers(0, 1, &cb);
    }

    ID3D11ShaderResourceView* nullSrv = nullptr;
    D3D11_VIEWPORT vp{};

    const bool haveCapture = capture && capture->srv && capture->width > 0 && capture->height > 0;
    if (haveCapture) {
        // Pass 1: full monitor capture -> quarter-res pane crop (4x4 box downsample).
        GlassConstants c{};
        c.rect[0] = static_cast<float>(params.offsetX);
        c.rect[1] = static_cast<float>(params.offsetY);
        c.rect[2] = static_cast<float>(width_);
        c.rect[3] = static_cast<float>(height_);
        c.blur[0] = 1.0f / static_cast<float>(capture->width);
        c.blur[1] = 1.0f / static_cast<float>(capture->height);
        upload(c);

        ID3D11RenderTargetView* rtv = rtvA_.Get();
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        vp = {0.0f, 0.0f, static_cast<float>(qWidth_), static_cast<float>(qHeight_), 0.0f, 1.0f};
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShader(gpu_->DownsampleShader(), nullptr, 0);
        ID3D11ShaderResourceView* srv = capture->srv;
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 1, &nullSrv);

        // Pass 2: horizontal Gaussian blur at quarter resolution.
        GlassConstants c2{};
        c2.blur[0] = 1.0f / static_cast<float>(qWidth_);
        c2.blur[1] = 0.0f;
        c2.blur[2] = sigmaQ;
        upload(c2);

        rtv = rtvB_.Get();
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->PSSetShader(gpu_->BlurShader(), nullptr, 0);
        srv = srvA_.Get();
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(0, 1, &nullSrv);
    }

    // Final pass: vertical Gaussian blur (upsampling from quarter res), tint,
    // rounded corners, rim highlight, grain and optional accent outline.
    GlassConstants c3{};
    c3.rect[0] = static_cast<float>(width_);
    c3.rect[1] = static_cast<float>(height_);
    c3.rect[2] = static_cast<float>(std::max(0, params.cornerRadiusDip)) * dpiScale;
    c3.rect[3] = dpiScale;  // shader expects the DPI scale, not raw DPI
    c3.blur[0] = 0.0f;
    c3.blur[1] = 1.0f / static_cast<float>(qHeight_);
    c3.blur[2] = sigmaQ;
    c3.tint[0] = style.r;
    c3.tint[1] = style.g;
    c3.tint[2] = style.b;
    c3.tint[3] = style.alpha;
    c3.look[0] = style.brightness;
    c3.look[1] = params.interactive ? 1.0f : 0.0f;
    c3.look[2] = params.hovered ? 1.0f : 0.0f;
    c3.look[3] = 1.0f;
    c3.fx[0] = 0.018f;
    c3.fx[1] = 0.70f;
    c3.peek[0] = params.peekX;
    c3.peek[1] = params.peekY;
    c3.peek[2] = params.peekRadiusPx;
    c3.peek[3] = (haveCapture && params.peek && params.peekRadiusPx > 0.0f) ? 1.0f : 0.0f;
    if (haveCapture) {
        c3.raw[0] = static_cast<float>(capture->width);
        c3.raw[1] = static_cast<float>(capture->height);
        c3.raw[2] = static_cast<float>(params.offsetX);
        c3.raw[3] = static_cast<float>(params.offsetY);
    }
    upload(c3);

    ID3D11RenderTargetView* backRtv = backRtv_.Get();
    ctx->OMSetRenderTargets(1, &backRtv, nullptr);
    vp = {0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    ctx->RSSetViewports(1, &vp);
    ctx->PSSetShader(gpu_->CompositeShader(), nullptr, 0);
    ID3D11ShaderResourceView* compositeSrvs[2] = {nullptr, nullptr};
    if (haveCapture) {
        compositeSrvs[0] = srvB_.Get();
        compositeSrvs[1] = capture->srv;
    }
    ctx->PSSetShaderResources(0, 2, compositeSrvs);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* nullSrvs[2] = {nullptr, nullptr};
    ctx->PSSetShaderResources(0, 2, nullSrvs);

    if (!snapshotBmpPath.empty()) {
        SaveBackbufferBmp(snapshotBmpPath);
    }

    UnbindPipeline();
    const HRESULT hr = swapChain_->Present(0, 0);
    if (FAILED(hr)) {
        static unsigned long lastLoggedHr = 0;
        if (static_cast<unsigned long>(hr) != lastLoggedHr) {
            lastLoggedHr = static_cast<unsigned long>(hr);
            Log("gfx: Present failed: 0x%08lx", lastLoggedHr);
        }
    }
    // Next frame gets whichever buffer DXGI makes current.
    backRtv_.Reset();
    backBuffer_.Reset();
}

namespace {

bool SaveTextureBmp(GraphicsDevice& gpu, ID3D11Texture2D* texture, UINT width, UINT height, const std::wstring& path) {
    if (!texture || !gpu.Device() || !gpu.Context()) {
        return false;
    }
    ID3D11Device* device = gpu.Device();
    ID3D11DeviceContext* ctx = gpu.Context();

    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    HRESULT hr = device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf());
    if (FAILED(hr)) {
        Log("gfx: snapshot staging texture failed: 0x%08lx", static_cast<unsigned long>(hr));
        return false;
    }
    ctx->CopyResource(staging.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr) || !mapped.pData) {
        Log("gfx: snapshot map failed: 0x%08lx", static_cast<unsigned long>(hr));
        return false;
    }

    const UINT rowBytes = width * 4;
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + rowBytes * height;
    BITMAPINFOHEADER infoHeader{};
    infoHeader.biSize = sizeof(BITMAPINFOHEADER);
    infoHeader.biWidth = static_cast<LONG>(width);
    infoHeader.biHeight = static_cast<LONG>(height);
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 32;
    infoHeader.biCompression = BI_RGB;
    infoHeader.biSizeImage = rowBytes * height;

    FILE* file = nullptr;
    _wfopen_s(&file, path.c_str(), L"wb");
    if (!file) {
        ctx->Unmap(staging.Get(), 0);
        Log("gfx: could not open snapshot path");
        return false;
    }
    std::fwrite(&fileHeader, sizeof(fileHeader), 1, file);
    std::fwrite(&infoHeader, sizeof(infoHeader), 1, file);
    const auto* base = static_cast<const uint8_t*>(mapped.pData);
    for (UINT y = 0; y < height; ++y) {
        const UINT srcRow = height - 1 - y;
        std::fwrite(base + static_cast<size_t>(srcRow) * mapped.RowPitch, 1, rowBytes, file);
    }
    std::fclose(file);
    ctx->Unmap(staging.Get(), 0);
    return true;
}

}  // namespace

bool GlassRenderer::SaveBackbufferBmp(const std::wstring& path) {
    if (!gpu_ || !backBuffer_) {
        return false;
    }
    const bool ok = SaveTextureBmp(*gpu_, backBuffer_.Get(), width_, height_, path);
    if (ok) {
        Log("gfx: snapshot saved");
    }
    return ok;
}

}  // namespace sb
