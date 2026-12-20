#pragma once

#include <winrt/Windows.Graphics.Capture.h>

#include <memory>
#include <mutex>
#include <string>

#include "gfx.h"

namespace sb {

// Captures one monitor with Windows.Graphics.Capture on a worker thread and
// keeps a GPU copy of the latest frame (cursor excluded, no yellow border).
// Panes pull that copy while holding GraphicsDevice::Mutex() + this Mutex().
class MonitorCapture {
public:
    explicit MonitorCapture(GraphicsDevice& gpu);
    ~MonitorCapture();

    MonitorCapture(const MonitorCapture&) = delete;
    MonitorCapture& operator=(const MonitorCapture&) = delete;

    bool Start(HMONITOR monitor, HWND hwnd, UINT frameMsg, UINT recaptureMsg, std::wstring& error);
    void Stop();
    bool Active() const { return session_ != nullptr; }
    HMONITOR Monitor() const { return monitor_; }

    std::mutex& Mutex() { return state_->mutex; }
    // Caller must hold Mutex(). The view stays valid until Mutex() is released.
    CaptureView ViewUnlocked() const;

private:
    struct State {
        std::mutex mutex;
        GraphicsDevice* gpu = nullptr;
        HWND hwnd = nullptr;
        UINT frameMsg = 0;
        UINT recaptureMsg = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        UINT width = 0;
        UINT height = 0;
    };

    static void HandleFrame(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool& sender,
                            const std::shared_ptr<State>& state);
    void Cleanup();

    GraphicsDevice& gpu_;
    std::shared_ptr<State> state_;
    HMONITOR monitor_ = nullptr;
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item_{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
    winrt::event_token frameToken_{};
    winrt::event_token closedToken_{};
};

}  // namespace sb
