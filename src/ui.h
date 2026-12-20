#pragma once

#include <windows.h>

#include <climits>
#include <string>

#include "settings.h"

namespace sb {

class App;
class PaneWindow;

struct ControlsState {
    int blur = 24;
    GlassStyle style = GlassStyle::Frost;
    bool interactive = true;
    bool panesVisible = true;
    bool startWithWindows = false;
    int paneCount = 1;
    bool canRemovePane = false;
    bool dodge = false;
    bool peek = false;
    int peekRadius = kDefaultPeekRadiusDip;
};

// The small visible "Menu" pill that lives inside every adjustable pane.
class PaneMenuButton {
public:
    PaneMenuButton();
    ~PaneMenuButton();

    PaneMenuButton(const PaneMenuButton&) = delete;
    PaneMenuButton& operator=(const PaneMenuButton&) = delete;

    bool Create(App& app, PaneWindow& pane);
    void Destroy();
    void UpdateFromPane(const RECT& paneRect, int dpi, bool paneVisible, bool interactive);
    void SetActive(bool active);
    HWND Hwnd() const { return hwnd_; }
    RECT ScreenRect() const { return RECT{x_, y_, x_ + width_, y_ + height_}; }

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);
    void Render();

    App* app_ = nullptr;
    PaneWindow* pane_ = nullptr;
    HWND hwnd_ = nullptr;
    int x_ = 0;
    int y_ = 0;
    int width_ = 0;
    int height_ = 0;
    int dpi_ = 96;
    bool paneVisible_ = false;
    bool interactive_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    bool active_ = false;
    bool trackingMouse_ = false;
    bool shown_ = false;
    int lastX_ = INT_MIN;
    int lastY_ = INT_MIN;
    int lastW_ = -1;
    int lastH_ = -1;
    std::wstring snapshotDir_;
    unsigned snapshotCount_ = 0;
};

// A clearly visible "Dodge ON ... turn off" pill shown on panes while mouse
// dodge mode is active. Clickable (turns dodge off) while panes are adjustable;
// click-through with an explicit hotkey hint while panes are locked.
class DodgeBadge {
public:
    DodgeBadge();
    ~DodgeBadge();

    DodgeBadge(const DodgeBadge&) = delete;
    DodgeBadge& operator=(const DodgeBadge&) = delete;

    bool Create(App& app, PaneWindow& pane);
    void Destroy();
    void UpdateFromPane(const RECT& paneRect, const RECT& menuRect, int dpi, bool paneVisible, bool interactive, bool dodgeActive);
    HWND Hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);
    void Render();

    App* app_ = nullptr;
    PaneWindow* pane_ = nullptr;
    HWND hwnd_ = nullptr;
    int x_ = 0;
    int y_ = 0;
    int width_ = 0;
    int height_ = 0;
    int dpi_ = 96;
    bool paneVisible_ = false;
    bool interactive_ = false;
    bool dodgeActive_ = false;
    bool clickThrough_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    bool trackingMouse_ = false;
    bool shown_ = false;
    int lastX_ = INT_MIN;
    int lastY_ = INT_MIN;
    int lastW_ = -1;
    int lastH_ = -1;
    bool lastInteractive_ = false;
    bool lastDodge_ = false;
    std::wstring snapshotDir_;
    unsigned snapshotCount_ = 0;
};

// The visible controls panel: blur slider, glass styles, lock/new/remove/hide,
// Start with Windows, help and exit. Per-pixel layered window drawn with GDI+.
class ControlPanel {
public:
    ControlPanel();
    ~ControlPanel();

    ControlPanel(const ControlPanel&) = delete;
    ControlPanel& operator=(const ControlPanel&) = delete;

    bool Create(App& app, HINSTANCE instance);
    void Destroy();
    bool IsOpen() const;
    HWND Hwnd() const { return hwnd_; }

    SIZE WindowSizeForDpi(int dpi) const;
    void ShowAnchoredToButton(const RECT& buttonRect, int dpi);
    void ShowAnchoredToCursor(POINT cursor, int dpi);
    void Hide(bool notifyApp);
    void Sync(const ControlsState& state);
    void BringToTop();

private:
    enum HitId {
        kHitNone = -1,
        kHitHelp = 1,
        kHitClose,
        kHitSlider,
        kHitStyle0,
        kHitStyle1,
        kHitStyle2,
        kHitStyle3,
        kHitDodge,
        kHitPeek,
        kHitPeekRadius,
        kHitLock,
        kHitNewPane,
        kHitRemovePane,
        kHitVisible,
        kHitStartup,
        kHitExit,
    };

    struct Layout {
        float scale = 1.0f;
        float ox = 0.0f;  // shadow margin: visible content starts here
        float oy = 0.0f;
        int winW = 1;
        int winH = 1;
        RECT rcHelp{};
        RECT rcClose{};
        RECT rcBadge{};
        RECT rcSliderTrack{};
        RECT rcSliderHit{};
        RECT rcStyle[4]{};
        RECT rcDodge{};
        RECT rcDodgeSwitch{};
        RECT rcPeek{};
        RECT rcPeekSwitch{};
        RECT rcPeekBadge{};
        RECT rcPeekRadiusTrack{};
        RECT rcPeekRadiusHit{};
        RECT rcLock{};
        RECT rcNewPane{};
        RECT rcRemove{};
        RECT rcVisibleToggle{};
        RECT rcStartupRow{};
        RECT rcStartupBox{};
        RECT rcExit{};
        RECT rcExitHit{};
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    Layout ComputeLayout(int dpi) const;
    int HitTest(int x, int y, const Layout& layout) const;
    bool IsHitInteractive(int hit) const;
    void UpdateHover(int x, int y);
    void UpdateCursor();
    void UpdateSliderFromPoint(int hit, int x, bool commit);
    void CommitActiveSlider();
    void Invoke(int hit);
    void ShowAt(int x, int y, int dpi);
    void Render();

    App* app_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    bool visible_ = false;
    bool suppressDeactivate_ = false;
    bool sliderDragging_ = false;
    bool trackingMouse_ = false;
    int hoverId_ = kHitNone;
    int pressedId_ = kHitNone;
    int activeSlider_ = kHitSlider;
    POINT lastMouse_{-1, -1};
    int dpi_ = 96;
    ControlsState state_{};
    std::wstring snapshotDir_;
    unsigned snapshotCount_ = 0;
};

}  // namespace sb
