#pragma once

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <wrl/client.h>

#include <mutex>
#include <string>

#include "settings.h"

namespace sb {

struct CaptureView {
    ID3D11ShaderResourceView* srv = nullptr;
    UINT width = 0;
    UINT height = 0;
};

struct RenderParams {
    UINT width = 0;
    UINT height = 0;
    int offsetX = 0;  // pane origin relative to its monitor's top-left, physical pixels
    int offsetY = 0;
    float dpiScale = 1.0f;
    int blurDip = 40;
    int cornerRadiusDip = 18;
    const StyleInfo* style = nullptr;
    bool interactive = false;
    bool hovered = false;

    // Peek lens: unblur a soft circle around the pointer (pane-local pixels).
    bool peek = false;
    float peekX = 0.0f;
    float peekY = 0.0f;
    float peekRadiusPx = 0.0f;
};

// Owns the shared D3D11 device, compiled shaders and the immediate-context lock.
class GraphicsDevice {
public:
    bool Initialize(std::wstring& error);
    void Release();

    ID3D11Device* Device() const { return device_.Get(); }
    ID3D11DeviceContext* Context() const { return context_.Get(); }
    IDXGIDevice* DxgiDevice() const { return dxgiDevice_.Get(); }
    const winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice& RtDevice() const { return rtDevice_; }
    std::mutex& Mutex() { return mutex_; }

    ID3D11VertexShader* VertexShader() const { return vsFull_.Get(); }
    ID3D11PixelShader* DownsampleShader() const { return psDown_.Get(); }
    ID3D11PixelShader* BlurShader() const { return psBlur_.Get(); }
    ID3D11PixelShader* CompositeShader() const { return psComposite_.Get(); }
    ID3D11SamplerState* Sampler() const { return sampler_.Get(); }
    ID3D11Buffer* ConstantBuffer() const { return cb_.Get(); }

private:
    std::mutex mutex_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice_;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice rtDevice_{nullptr};

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vsFull_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> psDown_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> psBlur_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> psComposite_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
};

// Per-pane DirectComposition swap chain and blur pipeline.
// Call Render() while holding GraphicsDevice::Mutex() and the capture's mutex.
class GlassRenderer {
public:
    GlassRenderer() = default;
    ~GlassRenderer();

    GlassRenderer(const GlassRenderer&) = delete;
    GlassRenderer& operator=(const GlassRenderer&) = delete;

    bool Initialize(GraphicsDevice& gpu, HWND hwnd, UINT width, UINT height, std::wstring& error);
    void Release();
    bool Resize(UINT width, UINT height, std::wstring* error = nullptr);
    void Render(const RenderParams& params, const CaptureView* capture, const std::wstring& snapshotBmpPath = {});

    UINT Width() const { return width_; }
    UINT Height() const { return height_; }
    HWND Hwnd() const { return hwnd_; }

private:
    bool CreateBackBuffer(std::wstring* error);
    bool CreateIntermediateTargets(std::wstring* error);
    void UnbindPipeline();
    bool SaveBackbufferBmp(const std::wstring& path);

    GraphicsDevice* gpu_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT width_ = 0;
    UINT height_ = 0;

    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> dcompTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> dcompVisual_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> backRtv_;

    UINT qWidth_ = 0;
    UINT qHeight_ = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texA_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texB_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srvA_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srvB_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtvA_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtvB_;
};

}  // namespace sb
