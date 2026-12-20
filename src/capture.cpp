#include "capture.h"

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>

#include "common.h"

namespace sb {

using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

MonitorCapture::MonitorCapture(GraphicsDevice& gpu) : gpu_(gpu), state_(std::make_shared<State>()) {
    state_->gpu = &gpu_;
}

MonitorCapture::~MonitorCapture() {
    Cleanup();
}

void MonitorCapture::Cleanup() {
    if (pool_) {
        try {
            if (frameToken_.value != 0) {
                pool_.FrameArrived(frameToken_);
            }
        } catch (...) {
        }
    }
    if (item_) {
        try {
            if (closedToken_.value != 0) {
                item_.Closed(closedToken_);
            }
        } catch (...) {
        }
    }
    frameToken_ = {};
    closedToken_ = {};

    if (state_) {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->hwnd = nullptr;
    }
    if (session_) {
        try {
            session_.Close();
        } catch (...) {
        }
    }
    session_ = nullptr;
    pool_ = nullptr;
    item_ = nullptr;
    monitor_ = nullptr;
}

void MonitorCapture::Stop() {
    Cleanup();
}

bool MonitorCapture::Start(HMONITOR monitor, HWND hwnd, UINT frameMsg, UINT recaptureMsg, std::wstring& error) {
    Cleanup();
    if (!monitor || !hwnd) {
        error = L"Invalid monitor or window.";
        return false;
    }

    try {
        if (!GraphicsCaptureSession::IsSupported()) {
            error = L"Windows Graphics Capture is not supported on this system.";
            return false;
        }

        auto interop = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        const HRESULT hr = interop->CreateForMonitor(monitor, winrt::guid_of<GraphicsCaptureItem>(), winrt::put_abi(item));
        if (FAILED(hr) || !item) {
            error = Format(L"Could not create a capture item for the monitor (0x%08lX).", static_cast<unsigned long>(hr));
            return false;
        }

        auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(gpu_.RtDevice(), DirectXPixelFormat::B8G8R8A8UIntNormalized, 2,
                                                                  item.Size());
        auto session = pool.CreateCaptureSession(item);
        try {
            session.IsCursorCaptureEnabled(false);
        } catch (const winrt::hresult_error&) {
        }
        try {
            session.IsBorderRequired(false);
        } catch (const winrt::hresult_error&) {
        }

        auto state = std::make_shared<State>();
        state->gpu = &gpu_;
        state->hwnd = hwnd;
        state->frameMsg = frameMsg;
        state->recaptureMsg = recaptureMsg;
        state_ = state;

        std::weak_ptr<State> weak = state;
        frameToken_ = pool.FrameArrived([weak](const Direct3D11CaptureFramePool& sender, const winrt::Windows::Foundation::IInspectable&) {
            if (auto locked = weak.lock()) {
                HandleFrame(sender, locked);
            }
        });
        closedToken_ = item.Closed([weak](const GraphicsCaptureItem&, const winrt::Windows::Foundation::IInspectable&) {
            if (auto locked = weak.lock()) {
                std::lock_guard<std::mutex> lock(locked->mutex);
                if (locked->hwnd && locked->recaptureMsg) {
                    PostMessageW(locked->hwnd, locked->recaptureMsg, 0, 0);
                }
            }
        });

        item_ = item;
        pool_ = pool;
        session_ = session;
        monitor_ = monitor;
        session.StartCapture();
        Log("capture: session started on monitor %p", monitor);
        return true;
    } catch (const winrt::hresult_error& e) {
        error = Format(L"Screen capture failed: %ls (0x%08lX)", e.message().c_str(), static_cast<unsigned long>(e.code()));
        Cleanup();
        return false;
    } catch (...) {
        error = L"Screen capture failed.";
        Cleanup();
        return false;
    }
}

void MonitorCapture::HandleFrame(const Direct3D11CaptureFramePool& sender, const std::shared_ptr<State>& state) {
    try {
        Direct3D11CaptureFrame frame = sender.TryGetNextFrame();
        if (!frame) {
            return;
        }

        auto surface = frame.Surface();
        auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        winrt::com_ptr<ID3D11Texture2D> frameTexture;
        const HRESULT hr = access->GetInterface(IID_PPV_ARGS(frameTexture.put()));
        if (FAILED(hr) || !frameTexture) {
            return;
        }

        D3D11_TEXTURE2D_DESC frameDesc{};
        frameTexture->GetDesc(&frameDesc);
        if (frameDesc.Width == 0 || frameDesc.Height == 0) {
            return;
        }

        std::lock_guard<std::mutex> gpuLock(state->gpu->Mutex());
        std::lock_guard<std::mutex> stateLock(state->mutex);
        if (!state->hwnd) {
            return;
        }

        if (!state->texture || state->width != frameDesc.Width || state->height != frameDesc.Height) {
            state->texture.Reset();
            state->srv.Reset();
            state->width = 0;
            state->height = 0;

            D3D11_TEXTURE2D_DESC td{};
            td.Width = frameDesc.Width;
            td.Height = frameDesc.Height;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = frameDesc.Format;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(state->gpu->Device()->CreateTexture2D(&td, nullptr, state->texture.GetAddressOf()))) {
                return;
            }
            if (FAILED(state->gpu->Device()->CreateShaderResourceView(state->texture.Get(), nullptr, state->srv.GetAddressOf()))) {
                state->texture.Reset();
                return;
            }
            state->width = frameDesc.Width;
            state->height = frameDesc.Height;
        }

        state->gpu->Context()->CopyResource(state->texture.Get(), frameTexture.get());
        PostMessageW(state->hwnd, state->frameMsg, 0, 0);
    } catch (const winrt::hresult_error& e) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LogW(L"capture: frame handler error: %ls (0x%08lX)", e.message().c_str(), static_cast<unsigned long>(e.code()));
        }
    } catch (...) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log("capture: frame handler failed");
        }
    }
}

CaptureView MonitorCapture::ViewUnlocked() const {
    if (!state_) {
        return {};
    }
    return CaptureView{state_->srv.Get(), state_->width, state_->height};
}

}  // namespace sb
