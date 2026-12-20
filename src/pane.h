#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "capture.h"
#include "gfx.h"
#include "ui.h"

namespace sb {

class App;

class PaneWindow {
public:
    PaneWindow(App& app, GraphicsDevice& gpu, int id);
    ~PaneWindow();

    PaneWindow(const PaneWindow&) = delete;
    PaneWindow& operator=(const PaneWindow&) = delete;

    static bool RegisterWindowClass(HINSTANCE instance);

    bool Create(const RECT& rect, bool interactive, std::wstring& error);
    void Destroy();

    HWND Hwnd() const { return hwnd_; }
    RECT Rect() const;
    bool IsVisible() const { return visible_; }
    bool IsDragging() const { return dragging_; }

    void SetInteractive(bool interactive);
    void SetVisible(bool visible);
    void SetRectTopmost(const RECT& rect);
    void BringToTop();
    void RequestRender();
    void CancelDrag();

    RECT MenuButtonRect() const;
    void SetMenuButtonActive(bool active);
    int Dpi() const;
    RECT RestingRect() const { return restingRect_; }

    // Mouse dodge mode: the bottom edge floats kDodgeGap above the cursor.
    void SetDodgeMode(bool active);
    bool IsDodgeMode() const { return dodgeMode_; }
    void TickDodge(const POINT& cursor, float dtSeconds);

    // Peek mode: unblur a soft circle around the cursor (never with dodge).
    void SetPeekMode(bool active);
    bool IsPeekMode() const { return peekMode_; }
    void TickPeek(const POINT& cursor);

private:
    enum class Zone {
        None,
        Move,
        Left,
        Right,
        Top,
        Bottom,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void Render();
    void UpdateMenuButton();
    bool EnsureCaptureForCurrentMonitor();
    void ScheduleRecapture(UINT delayMs);

    Zone ComputeZone(int x, int y) const;
    static HCURSOR CursorForZone(Zone zone);
    void UpdateCursor();
    void OnLButtonDown(int x, int y);
    void OnMouseMove(int x, int y);
    void OnMouseLeave();
    void UpdateDrag();
    void FinishDrag();
    void EnsureInsideMonitor(RECT& rect) const;

    App& app_;
    GraphicsDevice& gpu_;
    int id_ = 0;
    HWND hwnd_ = nullptr;

    GlassRenderer renderer_;
    std::unique_ptr<MonitorCapture> capture_;
    PaneMenuButton menuButton_;
    DodgeBadge dodgeBadge_;
    HMONITOR monitor_ = nullptr;

    bool interactive_ = false;
    bool visible_ = false;
    bool hovered_ = false;
    bool trackingMouse_ = false;
    bool dragging_ = false;
    Zone dragZone_ = Zone::None;
    Zone hoverZone_ = Zone::None;
    POINT dragStartCursor_{};
    RECT dragStartRect_{};

    std::wstring snapshotDir_;

    RECT restingRect_{};
    bool dodgeMode_ = false;
    float dodgeCurrentBottom_ = 0.0f;
    bool peekMode_ = false;
    POINT peekCursor_{-100000, -100000};
};

}  // namespace sb
