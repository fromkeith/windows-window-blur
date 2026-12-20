#include "pane.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "app.h"
#include "common.h"

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace sb {

namespace {

constexpr UINT_PTR kTimerRecapture = 1;

bool PointInRect(const RECT& r, const POINT& p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

}  // namespace

PaneWindow::PaneWindow(App& app, GraphicsDevice& gpu, int id) : app_(app), gpu_(gpu), id_(id) {}

PaneWindow::~PaneWindow() {
    Destroy();
}

bool PaneWindow::RegisterWindowClass(HINSTANCE instance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = instance;
    wc.lpszClassName = kPaneClass;
    wc.hCursor = nullptr;
    wc.hbrBackground = nullptr;
    const ATOM atom = RegisterClassExW(&wc);
    return atom != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool PaneWindow::Create(const RECT& rect, bool interactive, std::wstring& error) {
    interactive_ = interactive;
    visible_ = false;
    hovered_ = false;
    dragging_ = false;
    dragZone_ = Zone::None;

    const int width = std::max(1, static_cast<int>(rect.right - rect.left));
    const int height = std::max(1, static_cast<int>(rect.bottom - rect.top));

    DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    if (!interactive_) {
        exStyle |= WS_EX_LAYERED | WS_EX_TRANSPARENT;
    }

    hwnd_ = CreateWindowExW(exStyle, kPaneClass, L"ScreenBlurPane", WS_POPUP, rect.left, rect.top, width, height, nullptr,
                            nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) {
        error = Format(L"Could not create the glass pane window (error %lu).", GetLastError());
        return false;
    }

    if (!interactive_) {
        SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    }

    if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        // Without capture exclusion the monitor capture would contain this very
        // pane, producing a feedback loop. Refuse to run rather than show that.
        error = Format(
            L"ScreenBlur could not exclude its pane from screen capture (error %lu).\n\n"
            L"Windows 10 version 2004 or later (Windows 11 recommended) is required.",
            GetLastError());
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    if (!renderer_.Initialize(gpu_, hwnd_, static_cast<UINT>(width), static_cast<UINT>(height), error)) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        renderer_.Release();
        return false;
    }

    capture_ = std::make_unique<MonitorCapture>(gpu_);
    snapshotDir_ = GetEnv(L"SCREENBLUR_SNAPSHOT_DIR");
    if (!menuButton_.Create(app_, *this)) {
        Log("pane %d: menu button could not be created (continuing without it)", id_);
    }
    if (!dodgeBadge_.Create(app_, *this)) {
        Log("pane %d: dodge badge could not be created (continuing without it)", id_);
    }

    restingRect_ = RECT{rect.left, rect.top, rect.left + width, rect.top + height};
    dodgeCurrentBottom_ = static_cast<float>(restingRect_.bottom);

    visible_ = true;
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, rect.left, rect.top, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    Render();
    Log("pane %d: created at %ld,%ld %dx%d interactive=%d", id_, rect.left, rect.top, width, height, interactive_ ? 1 : 0);
    return true;
}

void PaneWindow::Destroy() {
    HWND hwnd = hwnd_;
    if (capture_) {
        capture_->Stop();
    }
    menuButton_.Destroy();
    dodgeBadge_.Destroy();
    if (hwnd) {
        CancelDrag();
        DestroyWindow(hwnd);
    }
    hwnd_ = nullptr;
    capture_.reset();
    renderer_.Release();
}

RECT PaneWindow::MenuButtonRect() const {
    return menuButton_.ScreenRect();
}

void PaneWindow::SetMenuButtonActive(bool active) {
    menuButton_.SetActive(active);
}

int PaneWindow::Dpi() const {
    return DpiForWindowSafe(hwnd_);
}

void PaneWindow::UpdateMenuButton() {
    if (!hwnd_) return;
    const int dpi = DpiForWindowSafe(hwnd_);
    const RECT rect = Rect();
    if (menuButton_.Hwnd()) {
        menuButton_.UpdateFromPane(rect, dpi, visible_, interactive_);
    }
    if (dodgeBadge_.Hwnd()) {
        dodgeBadge_.UpdateFromPane(rect, menuButton_.ScreenRect(), dpi, visible_, interactive_, dodgeMode_);
    }
}

void PaneWindow::SetDodgeMode(bool active) {
    if (!hwnd_ || dodgeMode_ == active) {
        return;
    }
    dodgeMode_ = active;
    if (active) {
        dodgeCurrentBottom_ = static_cast<float>(Rect().bottom);
        UpdateMenuButton();
        Log("pane %d: dodge mode on", id_);
        return;
    }

    dodgeCurrentBottom_ = static_cast<float>(restingRect_.bottom);
    if (restingRect_.right > restingRect_.left && restingRect_.bottom > restingRect_.top) {
        SetWindowPos(hwnd_, HWND_TOPMOST, restingRect_.left, restingRect_.top, restingRect_.right - restingRect_.left,
                     restingRect_.bottom - restingRect_.top,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER | (visible_ ? SWP_SHOWWINDOW : 0));
    }
    UpdateMenuButton();
    if (visible_) {
        Render();
    }
    Log("pane %d: dodge mode off, restored to %ldx%ld", id_, restingRect_.right - restingRect_.left,
        restingRect_.bottom - restingRect_.top);
}

void PaneWindow::TickDodge(const POINT& cursor, float dtSeconds) {
    if (!dodgeMode_ || !visible_ || !hwnd_ || dragging_) {
        return;
    }
    const RECT base = restingRect_;
    const int baseLeft = base.left;
    const int baseTop = base.top;
    const int baseRight = base.right;
    const int baseBottom = base.bottom;
    if (baseRight <= baseLeft || baseBottom <= baseTop) {
        return;
    }

    const float s = DpiScale(DpiForWindowSafe(hwnd_));
    const int gap = LRound(28.0f * s);
    const int minHeight = LRound(kMinPaneHeightDip * s);
    const int minBottom = std::min(baseBottom, baseTop + minHeight);

    // The bottom edge always floats one gap above the cursor while the cursor
    // is horizontally within the pane and at/below its top edge. Moving the
    // cursor up pulls the edge up (shrinks); moving it down lets it extend,
    // up to the saved resting height. Leaving the pane's columns restores it.
    int targetBottom = baseBottom;
    if (cursor.x >= baseLeft && cursor.x < baseRight && cursor.y >= baseTop) {
        targetBottom = std::clamp(static_cast<int>(cursor.y) - gap, minBottom, baseBottom);
    }

    if (dodgeCurrentBottom_ <= 0.0f) {
        dodgeCurrentBottom_ = static_cast<float>(Rect().bottom);
    }
    const float target = static_cast<float>(targetBottom);
    const float alpha = 1.0f - std::exp(-std::max(0.001f, dtSeconds) / 0.032f);
    float current = dodgeCurrentBottom_ + (target - dodgeCurrentBottom_) * alpha;
    if (std::fabs(target - current) < 0.4f) {
        current = target;
    }
    dodgeCurrentBottom_ = current;

    const int newBottom = LRound(current);
    const RECT win = Rect();
    if (win.left != baseLeft || win.top != baseTop || win.right != baseRight || win.bottom != newBottom) {
        const int height = std::max(1, newBottom - baseTop);
        SetWindowPos(hwnd_, HWND_TOPMOST, baseLeft, baseTop, baseRight - baseLeft, height,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

void PaneWindow::SetPeekMode(bool active) {
    if (peekMode_ == active) {
        return;
    }
    peekMode_ = active;
    if (!active) {
        peekCursor_ = POINT{-100000, -100000};
    }
    if (visible_) {
        Render();
    }
    Log("pane %d: peek mode %s", id_, active ? "on" : "off");
}

void PaneWindow::TickPeek(const POINT& cursor) {
    if (!peekMode_ || !visible_ || !hwnd_) {
        return;
    }
    RECT windowRect{};
    if (!GetWindowRect(hwnd_, &windowRect)) {
        return;
    }
    const bool inside = cursor.x >= windowRect.left && cursor.x < windowRect.right && cursor.y >= windowRect.top &&
                        cursor.y < windowRect.bottom;
    if (inside) {
        if (peekCursor_.x == cursor.x && peekCursor_.y == cursor.y) {
            return;
        }
        peekCursor_ = cursor;
        Render();
    } else if (peekCursor_.x != -100000) {
        peekCursor_ = POINT{-100000, -100000};
        Render();
    }
}

RECT PaneWindow::Rect() const {
    RECT r{};
    if (hwnd_) {
        GetWindowRect(hwnd_, &r);
    }
    return r;
}

void PaneWindow::SetRectTopmost(const RECT& r) {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top),
                 SWP_NOACTIVATE | SWP_NOOWNERZORDER | (visible_ ? SWP_SHOWWINDOW : 0));
}

void PaneWindow::BringToTop() {
    if (!hwnd_ || !visible_) return;
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    UpdateMenuButton();
}

void PaneWindow::RequestRender() {
    if (hwnd_) {
        PostMessageW(hwnd_, WM_APP_RENDER, 0, 0);
    }
}

void PaneWindow::CancelDrag() {
    if (dragging_) {
        dragging_ = false;
        dragZone_ = Zone::None;
        if (hwnd_ && GetCapture() == hwnd_) {
            ReleaseCapture();
        }
    }
    hovered_ = false;
    trackingMouse_ = false;
}

void PaneWindow::SetInteractive(bool interactive) {
    if (!hwnd_) return;
    if (interactive_ == interactive) {
        Render();
        return;
    }
    if (!interactive) {
        CancelDrag();
    }
    interactive_ = interactive;
    hovered_ = false;
    trackingMouse_ = false;

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (interactive) {
        exStyle &= ~(WS_EX_LAYERED | WS_EX_TRANSPARENT);
    } else {
        exStyle |= (WS_EX_LAYERED | WS_EX_TRANSPARENT);
    }
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle);
    if (!interactive) {
        SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    }

    RECT r = Rect();
    SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    UpdateMenuButton();
    if (visible_) {
        Render();
    }
    Log("pane %d: interactive=%d", id_, interactive ? 1 : 0);
}

void PaneWindow::SetVisible(bool visible) {
    if (!hwnd_ || visible_ == visible) return;
    if (visible) {
        visible_ = true;
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        RECT r = Rect();
        SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
        UpdateMenuButton();
        Render();
    } else {
        CancelDrag();
        KillTimer(hwnd_, kTimerRecapture);
        hovered_ = false;
        trackingMouse_ = false;
        visible_ = false;
        if (capture_) {
            capture_->Stop();
        }
        monitor_ = nullptr;
        UpdateMenuButton();
        ShowWindow(hwnd_, SW_HIDE);
    }
    Log("pane %d: visible=%d", id_, visible ? 1 : 0);
}

void PaneWindow::ScheduleRecapture(UINT delayMs) {
    if (!hwnd_) return;
    KillTimer(hwnd_, kTimerRecapture);
    SetTimer(hwnd_, kTimerRecapture, delayMs, nullptr);
}

bool PaneWindow::EnsureCaptureForCurrentMonitor() {
    if (!capture_ || !hwnd_) return false;
    HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    if (!monitor) return false;
    if (monitor_ == monitor && capture_->Active()) {
        return true;
    }

    capture_->Stop();
    monitor_ = monitor;
    std::wstring error;
    if (!capture_->Start(monitor, hwnd_, WM_APP_FRAME, WM_APP_RECAPTURE, error)) {
        LogW(L"pane %d: capture start failed: %ls", id_, error.c_str());
        ScheduleRecapture(1000);
        return false;
    }
    KillTimer(hwnd_, kTimerRecapture);
    return true;
}

void PaneWindow::Render() {
    if (!hwnd_ || !visible_ || !capture_) {
        return;
    }
    if (renderer_.Width() == 0 || renderer_.Height() == 0) {
        return;
    }

    RECT windowRect{};
    if (!GetWindowRect(hwnd_, &windowRect)) {
        return;
    }
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    UpdateMenuButton();

    if (static_cast<UINT>(width) != renderer_.Width() || static_cast<UINT>(height) != renderer_.Height()) {
        std::wstring error;
        if (!renderer_.Resize(static_cast<UINT>(width), static_cast<UINT>(height), &error)) {
            static int resizeFailures = 0;
            if (resizeFailures++ < 3) {
                LogW(L"pane %d: %ls", id_, error.c_str());
            }
        }
    }

    EnsureCaptureForCurrentMonitor();
    if (!monitor_) {
        return;
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor_, &mi)) {
        return;
    }

    const Settings& settings = app_.GetSettings();
    RenderParams params{};
    params.width = static_cast<UINT>(width);
    params.height = static_cast<UINT>(height);
    params.offsetX = windowRect.left - mi.rcMonitor.left;
    params.offsetY = windowRect.top - mi.rcMonitor.top;
    params.dpiScale = DpiScale(DpiForWindowSafe(hwnd_));
    params.blurDip = settings.blur;
    params.cornerRadiusDip = settings.cornerRadius;
    params.style = &StyleInfoFor(settings.style);
    params.interactive = interactive_;
    params.hovered = interactive_ && hovered_;
    if (peekMode_ && peekCursor_.x > -99999) {
        const int localX = peekCursor_.x - windowRect.left;
        const int localY = peekCursor_.y - windowRect.top;
        if (localX >= 0 && localX < width && localY >= 0 && localY < height) {
            params.peek = true;
            params.peekX = static_cast<float>(localX) + 0.5f;
            params.peekY = static_cast<float>(localY) + 0.5f;
            params.peekRadiusPx = static_cast<float>(std::clamp(settings.peekRadius, kMinPeekRadiusDip, kMaxPeekRadiusDip)) *
                                  params.dpiScale;
        }
    }

    std::wstring snapshotPath;
    {
        // Keep this lock order everywhere: GPU mutex, then capture mutex.
        std::lock_guard<std::mutex> gpuLock(gpu_.Mutex());
        std::lock_guard<std::mutex> capLock(capture_->Mutex());
        CaptureView view = capture_->ViewUnlocked();
        if (!snapshotDir_.empty() && view.srv) {
            snapshotPath = Format(L"%ls\\pane%d.bmp", snapshotDir_.c_str(), id_);
        }
        renderer_.Render(params, view.srv ? &view : nullptr, snapshotPath);
    }
}

PaneWindow::Zone PaneWindow::ComputeZone(int x, int y) const {
    int width = 0, height = 0;
    RECT rc{};
    if (hwnd_ && GetClientRect(hwnd_, &rc)) {
        width = rc.right - rc.left;
        height = rc.bottom - rc.top;
    }
    if (width <= 0 || height <= 0) {
        return Zone::Move;
    }

    const float scale = DpiScale(DpiForWindowSafe(hwnd_));
    const int edge = std::max(4, LRound(7.0f * scale));
    int corner = std::max(edge + 4, LRound(20.0f * scale));
    corner = std::min(corner, std::max(edge, std::min(width, height) / 2));

    const bool nearLeft = x < corner;
    const bool nearRight = x >= width - corner;
    const bool nearTop = y < corner;
    const bool nearBottom = y >= height - corner;

    if (nearLeft && nearTop) return Zone::TopLeft;
    if (nearRight && nearTop) return Zone::TopRight;
    if (nearLeft && nearBottom) return Zone::BottomLeft;
    if (nearRight && nearBottom) return Zone::BottomRight;
    if (x < edge) return Zone::Left;
    if (x >= width - edge) return Zone::Right;
    if (y < edge) return Zone::Top;
    if (y >= height - edge) return Zone::Bottom;
    return Zone::Move;
}

HCURSOR PaneWindow::CursorForZone(Zone zone) {
    switch (zone) {
        case Zone::Left:
        case Zone::Right:
            return LoadCursorW(nullptr, IDC_SIZEWE);
        case Zone::Top:
        case Zone::Bottom:
            return LoadCursorW(nullptr, IDC_SIZENS);
        case Zone::TopLeft:
        case Zone::BottomRight:
            return LoadCursorW(nullptr, IDC_SIZENWSE);
        case Zone::TopRight:
        case Zone::BottomLeft:
            return LoadCursorW(nullptr, IDC_SIZENESW);
        case Zone::Move:
            return LoadCursorW(nullptr, IDC_SIZEALL);
        default:
            return LoadCursorW(nullptr, IDC_ARROW);
    }
}

void PaneWindow::UpdateCursor() {
    if (!hwnd_ || !interactive_) return;
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    ScreenToClient(hwnd_, &pt);
    const Zone zone = dragging_ ? dragZone_ : ComputeZone(pt.x, pt.y);
    SetCursor(CursorForZone(zone));
}

void PaneWindow::OnLButtonDown(int x, int y) {
    if (!interactive_ || !visible_ || dragging_) {
        return;
    }
    dragZone_ = ComputeZone(x, y);
    dragStartCursor_ = POINT{};
    GetCursorPos(&dragStartCursor_);
    dragStartRect_ = Rect();
    dragging_ = true;
    hovered_ = true;
    trackingMouse_ = false;
    SetCapture(hwnd_);
    SetCursor(CursorForZone(dragZone_));
    Render();
}

void PaneWindow::OnMouseMove(int x, int y) {
    if (!interactive_ || !visible_) {
        return;
    }
    if (dragging_) {
        UpdateDrag();
        return;
    }
    hoverZone_ = ComputeZone(x, y);
    if (!hovered_) {
        hovered_ = true;
        Render();
    }
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd_;
        if (TrackMouseEvent(&tme)) {
            trackingMouse_ = true;
        }
    }
    UpdateCursor();
}

void PaneWindow::OnMouseLeave() {
    trackingMouse_ = false;
    if (!dragging_ && hovered_) {
        hovered_ = false;
        hoverZone_ = Zone::None;
        Render();
    }
}

void PaneWindow::EnsureInsideMonitor(RECT& rect) const {
    const POINT center{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
    HMONITOR monitor = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) {
        return;
    }
    const RECT& work = mi.rcWork;
    const float scale = DpiScale(DpiForWindowSafe(hwnd_));
    const int minW = LRound(kMinPaneWidthDip * scale);
    const int minH = LRound(kMinPaneHeightDip * scale);
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;

    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    w = std::min(std::max(w, minW), workW);
    h = std::min(std::max(h, minH), workH);
    const int left = std::clamp<int>(rect.left, work.left, work.right - w);
    const int top = std::clamp<int>(rect.top, work.top, work.bottom - h);
    rect = RECT{left, top, left + w, top + h};
}

void PaneWindow::UpdateDrag() {
    if (!dragging_ || !hwnd_) {
        return;
    }

    POINT cursor{};
    GetCursorPos(&cursor);
    const int dx = cursor.x - dragStartCursor_.x;
    const int dy = cursor.y - dragStartCursor_.y;

    const float scale = DpiScale(DpiForWindowSafe(hwnd_));
    const int minW = LRound(kMinPaneWidthDip * scale);
    const int minH = LRound(kMinPaneHeightDip * scale);
    const int snapThreshold = std::max(4, LRound(10.0f * scale));

    HMONITOR monitor = MonitorFromPoint(POINT{cursor.x, cursor.y}, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) {
        return;
    }
    const RECT work = mi.rcWork;

    auto hasLeft = [](Zone z) { return z == Zone::Left || z == Zone::TopLeft || z == Zone::BottomLeft; };
    auto hasRight = [](Zone z) { return z == Zone::Right || z == Zone::TopRight || z == Zone::BottomRight; };
    auto hasTop = [](Zone z) { return z == Zone::Top || z == Zone::TopLeft || z == Zone::TopRight; };
    auto hasBottom = [](Zone z) { return z == Zone::Bottom || z == Zone::BottomLeft || z == Zone::BottomRight; };

    RECT r = dragStartRect_;
    const bool allowSnap = (GetKeyState(VK_MENU) & 0x8000) == 0;

    if (dragZone_ == Zone::Move) {
        OffsetRect(&r, dx, dy);
        if (allowSnap) {
            std::vector<int> xs{work.left, work.left + (work.right - work.left) / 2, work.right};
            std::vector<int> ys{work.top, work.top + (work.bottom - work.top) / 2, work.bottom};
            std::vector<RECT> others;
            app_.CollectOtherPaneRects(this, others);
            for (const RECT& o : others) {
                xs.push_back(o.left);
                xs.push_back(o.right);
                ys.push_back(o.top);
                ys.push_back(o.bottom);
            }
            auto nearestDelta = [snapThreshold](int value, const std::vector<int>& targets, int& deltaOut) {
                int bestAbs = snapThreshold + 1;
                int bestDelta = 0;
                for (int target : targets) {
                    const int delta = target - value;
                    const int absDelta = std::abs(delta);
                    if (absDelta < bestAbs) {
                        bestAbs = absDelta;
                        bestDelta = delta;
                    }
                }
                if (bestAbs <= snapThreshold) {
                    deltaOut = bestDelta;
                    return true;
                }
                return false;
            };

            int bestDx = 0;
            int bestAbsX = snapThreshold + 1;
            for (int edge : {static_cast<int>(r.left), static_cast<int>((r.left + r.right) / 2), static_cast<int>(r.right)}) {
                int delta = 0;
                if (nearestDelta(edge, xs, delta) && std::abs(delta) < bestAbsX) {
                    bestAbsX = std::abs(delta);
                    bestDx = delta;
                }
            }
            int bestDy = 0;
            int bestAbsY = snapThreshold + 1;
            for (int edge : {static_cast<int>(r.top), static_cast<int>((r.top + r.bottom) / 2), static_cast<int>(r.bottom)}) {
                int delta = 0;
                if (nearestDelta(edge, ys, delta) && std::abs(delta) < bestAbsY) {
                    bestAbsY = std::abs(delta);
                    bestDy = delta;
                }
            }
            OffsetRect(&r, bestDx, bestDy);
        }
    } else {
        const bool left = hasLeft(dragZone_);
        const bool right = hasRight(dragZone_);
        const bool top = hasTop(dragZone_);
        const bool bottom = hasBottom(dragZone_);

        auto clampResize = [&]() {
            if (left) r.left = std::clamp<int>(r.left, work.left, r.right - minW);
            if (right) r.right = std::clamp<int>(r.right, r.left + minW, work.right);
            if (top) r.top = std::clamp<int>(r.top, work.top, r.bottom - minH);
            if (bottom) r.bottom = std::clamp<int>(r.bottom, r.top + minH, work.bottom);
        };

        if (left) r.left = std::clamp<int>(dragStartRect_.left + dx, work.left, dragStartRect_.right - minW);
        if (right) r.right = std::clamp<int>(dragStartRect_.right + dx, dragStartRect_.left + minW, work.right);
        if (top) r.top = std::clamp<int>(dragStartRect_.top + dy, work.top, dragStartRect_.bottom - minH);
        if (bottom) r.bottom = std::clamp<int>(dragStartRect_.bottom + dy, dragStartRect_.top + minH, work.bottom);

        if (allowSnap) {
            std::vector<int> xs{work.left, work.left + (work.right - work.left) / 2, work.right};
            std::vector<int> ys{work.top, work.top + (work.bottom - work.top) / 2, work.bottom};
            std::vector<RECT> others;
            app_.CollectOtherPaneRects(this, others);
            for (const RECT& o : others) {
                xs.push_back(o.left);
                xs.push_back(o.right);
                ys.push_back(o.top);
                ys.push_back(o.bottom);
            }
            auto snapEdge = [snapThreshold](LONG& value, const std::vector<int>& targets) {
                int bestAbs = snapThreshold + 1;
                int bestTarget = 0;
                for (int target : targets) {
                    const int absDelta = std::abs(target - value);
                    if (absDelta < bestAbs) {
                        bestAbs = absDelta;
                        bestTarget = target;
                    }
                }
                if (bestAbs <= snapThreshold) {
                    value = static_cast<LONG>(bestTarget);
                }
            };
            if (left) snapEdge(r.left, xs);
            if (right) snapEdge(r.right, xs);
            if (top) snapEdge(r.top, ys);
            if (bottom) snapEdge(r.bottom, ys);
        }
        clampResize();
    }

    RECT current = Rect();
    if (!EqualRect(&current, &r)) {
        SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

void PaneWindow::FinishDrag() {
    if (!dragging_) {
        return;
    }
    dragging_ = false;
    dragZone_ = Zone::None;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }

    RECT r = Rect();
    EnsureInsideMonitor(r);
    restingRect_ = r;
    dodgeCurrentBottom_ = static_cast<float>(r.bottom);
    SetRectTopmost(r);
    Render();

    POINT cursor{};
    GetCursorPos(&cursor);
    const RECT now = Rect();
    hovered_ = PointInRect(now, cursor);
    trackingMouse_ = false;
    UpdateCursor();

    app_.OnPaneRectChanged();
}

LRESULT CALLBACK PaneWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<PaneWindow*>(create->lpCreateParams);
        if (!self) {
            return FALSE;
        }
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }

    auto* self = reinterpret_cast<PaneWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    const LRESULT result = self->WndProc(msg, wParam, lParam);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->hwnd_ = nullptr;
    }
    return result;
}

LRESULT PaneWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_NCHITTEST:
            return HTCLIENT;

        case WM_SETCURSOR:
            if (interactive_ && visible_ && LOWORD(lParam) == HTCLIENT) {
                UpdateCursor();
                return TRUE;
            }
            return DefWindowProcW(hwnd_, msg, wParam, lParam);

        case WM_MOUSEMOVE:
            OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            OnMouseLeave();
            return 0;

        case WM_LBUTTONDOWN:
            OnLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_LBUTTONUP:
            if (dragging_) {
                FinishDrag();
            }
            return 0;

        case WM_RBUTTONUP:
            if (interactive_ && visible_ && !dragging_) {
                app_.ShowPaneMenu(this);
            }
            return 0;

        case WM_CAPTURECHANGED:
            if (dragging_) {
                dragging_ = false;
                dragZone_ = Zone::None;
                hovered_ = false;
                trackingMouse_ = false;
                RECT r = Rect();
                EnsureInsideMonitor(r);
                restingRect_ = r;
                dodgeCurrentBottom_ = static_cast<float>(r.bottom);
                SetRectTopmost(r);
                app_.OnPaneRectChanged();
                Render();
            }
            return 0;

        case WM_WINDOWPOSCHANGED:
            Render();
            return 0;

        case WM_DPICHANGED:
            Render();
            return 0;

        case WM_DISPLAYCHANGE:
            if (capture_) {
                capture_->Stop();
            }
            monitor_ = nullptr;
            ScheduleRecapture(350);
            return 0;

        case WM_TIMER:
            if (wParam == kTimerRecapture) {
                KillTimer(hwnd_, kTimerRecapture);
                if (capture_) {
                    capture_->Stop();
                }
                monitor_ = nullptr;
                Render();
                return 0;
            }
            break;

        case WM_APP_FRAME:
        case WM_APP_RENDER:
            Render();
            return 0;

        case WM_APP_RECAPTURE:
            ScheduleRecapture(300);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, kTimerRecapture);
            CancelDrag();
            if (capture_) {
                capture_->Stop();
            }
            return 0;

        case WM_NCDESTROY:
            return DefWindowProcW(hwnd_, msg, wParam, lParam);

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

}  // namespace sb
