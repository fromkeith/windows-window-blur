#include "app.h"

#include <winrt/Windows.Graphics.Capture.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cstdlib>

#include "common.h"
#include "resource.h"

namespace sb {

namespace {

constexpr UINT IDM_OPEN_CONTROLS = 1000;
constexpr UINT IDM_TOGGLE_INTERACTIVE = 1001;
constexpr UINT IDM_TOGGLE_VISIBLE = 1002;
constexpr UINT IDM_NEW_PANE = 1003;
constexpr UINT IDM_START_WITH_WINDOWS = 1005;
constexpr UINT IDM_ABOUT = 1006;
constexpr UINT IDM_EXIT = 1007;
constexpr UINT IDM_TOGGLE_DODGE = 1008;
constexpr UINT IDM_TOGGLE_PEEK = 1009;
constexpr UINT IDM_STYLE_FIRST = 1200;

constexpr int HK_TOGGLE_INTERACTIVE = 1;
constexpr int HK_TOGGLE_VISIBLE = 2;
constexpr int HK_NEW_PANE = 3;
constexpr int HK_TOGGLE_DODGE = 4;
constexpr int HK_TOGGLE_PEEK = 5;

constexpr UINT_PTR kTimerTrayRetry = 1;
constexpr UINT_PTR kTimerPointer = 2;
constexpr UINT kTrayIconId = 1;

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"ScreenBlur";

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

long long RectArea(const RECT& r) {
    const long long w = std::max(0L, r.right - r.left);
    const long long h = std::max(0L, r.bottom - r.top);
    return w * h;
}

long long DistanceToRectSquared(const POINT& p, const RECT& r) {
    long long dx = 0;
    if (p.x < r.left) dx = r.left - p.x;
    else if (p.x > r.right) dx = p.x - r.right;
    long long dy = 0;
    if (p.y < r.top) dy = r.top - p.y;
    else if (p.y > r.bottom) dy = p.y - r.bottom;
    return dx * dx + dy * dy;
}

RECT ClampRectToWork(const RECT& rect, const RECT& work, int minW, int minH) {
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;
    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    w = std::min(std::max(w, minW), workW);
    h = std::min(std::max(h, minH), workH);
    const int left = std::clamp<int>(rect.left, work.left, work.right - w);
    const int top = std::clamp<int>(rect.top, work.top, work.bottom - h);
    return RECT{left, top, left + w, top + h};
}

HMONITOR PrimaryMonitor() {
    struct Ctx {
        HMONITOR primary = nullptr;
        HMONITOR first = nullptr;
    } ctx;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (!c->first) c->first = monitor;
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(monitor, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY)) {
                c->primary = monitor;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.primary ? ctx.primary : ctx.first;
}

RECT MonitorWorkArea(HMONITOR monitor) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (monitor && GetMonitorInfoW(monitor, &mi)) {
        return mi.rcWork;
    }
    RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &fallback, 0);
    return fallback;
}

}  // namespace

App::App() = default;

App::~App() {
    Shutdown();
}

// ---------------------------------------------------------------------------
// Initialization and shutdown
// ---------------------------------------------------------------------------

InitResult App::Initialize(HINSTANCE instance, std::wstring& error) {
    instance_ = instance;

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\ScreenBlur.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        if (HWND existing = FindWindowW(kHostClass, nullptr)) {
            PostMessageW(existing, WM_APP_ACTIVATE, 0, 0);
        }
        return InitResult::AlreadyRunning;
    }
    instanceMutex_ = mutex;

    if (!CreateHostWindow(error)) {
        Shutdown();
        return InitResult::Failed;
    }
    if (!PaneWindow::RegisterWindowClass(instance_)) {
        error = Format(L"Could not register the glass pane window class (error %lu).", GetLastError());
        Shutdown();
        return InitResult::Failed;
    }
    if (!gpu_.Initialize(error)) {
        Shutdown();
        return InitResult::Failed;
    }

    try {
        if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
            error = L"Windows Graphics Capture is not available on this PC. ScreenBlur needs Windows 10 (version 1903 or later) or Windows 11.";
            Shutdown();
            return InitResult::Failed;
        }
    } catch (const winrt::hresult_error& e) {
        error = Format(L"Windows Graphics Capture is not available: %ls (0x%08lX)", e.message().c_str(),
                       static_cast<unsigned long>(e.code()));
        Shutdown();
        return InitResult::Failed;
    }

    Settings loaded;
    firstRun_ = !LoadSettings(loaded);
    settings_ = loaded;
    interactive_ = settings_.interactive;
    dodgeMode_ = settings_.dodge;
    peekMode_ = settings_.peek && !dodgeMode_;
    visible_ = true;

    std::vector<RECT> rects;
    if (settings_.panes.empty()) {
        rects.push_back(DefaultPaneRect());
    } else {
        for (const PaneRect& pr : settings_.panes) {
            if (static_cast<int>(rects.size()) >= kMaxPanes) break;
            rects.push_back(ClampPaneRectToBestMonitor(pr.ToRECT()));
        }
        if (rects.empty()) {
            rects.push_back(DefaultPaneRect());
        }
    }

    for (const RECT& r : rects) {
        if (!AddPaneAt(r, interactive_, error)) {
            Shutdown();
            return InitResult::Failed;
        }
    }
    if (panes_.empty()) {
        error = L"No glass panes could be created.";
        Shutdown();
        return InitResult::Failed;
    }

    if (!controls_.Create(*this, instance_)) {
        error = L"The ScreenBlur controls panel could not be created.";
        Shutdown();
        return InitResult::Failed;
    }

    startWithWindows_ = IsStartWithWindowsEnabled();
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    RegisterHotkeys();
    AddTrayIcon(firstRun_);

    initialized_ = true;
    SyncRectsFromWindows();
    SaveSettings(settings_);
    SyncControls();
    UpdatePointerTimer();
    if (dodgeMode_ || peekMode_) {
        TickPointerModes();
    }
    Log("app: initialized with %zu pane(s), interactive=%d, dodge=%d, peek=%d, blur=%d, style=%d", panes_.size(),
        interactive_ ? 1 : 0, dodgeMode_ ? 1 : 0, peekMode_ ? 1 : 0, settings_.blur, static_cast<int>(settings_.style));
    return InitResult::Ok;
}

int App::Run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void App::Shutdown() {
    if (shuttingDown_) {
        return;
    }
    shuttingDown_ = true;

    if (initialized_) {
        SyncRectsFromWindows();
        settings_.interactive = interactive_;
        SaveSettings(settings_);
    }

    if (host_) {
        KillTimer(host_, kTimerTrayRetry);
        KillTimer(host_, kTimerPointer);
    }
    pointerTimerRunning_ = false;
    RemoveTrayIcon();
    UnregisterHotkeys();

    controls_.Destroy();
    sourcePane_ = nullptr;

    panes_.clear();

    if (host_ && IsWindow(host_)) {
        DestroyWindow(host_);
    }
    host_ = nullptr;
    gpu_.Release();

    if (instanceMutex_) {
        CloseHandle(instanceMutex_);
        instanceMutex_ = nullptr;
    }
    initialized_ = false;
}

// ---------------------------------------------------------------------------
// Host window
// ---------------------------------------------------------------------------

bool App::CreateHostWindow(std::wstring& error) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HostWndProcStatic;
    wc.hInstance = instance_;
    wc.lpszClassName = kHostClass;
    wc.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        error = Format(L"Could not register the host window class (error %lu).", GetLastError());
        return false;
    }

    host_ = CreateWindowExW(0, kHostClass, kAppName, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance_, this);
    if (!host_) {
        error = Format(L"Could not create the host window (error %lu).", GetLastError());
        return false;
    }
    return true;
}

LRESULT CALLBACK App::HostWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<App*>(create->lpCreateParams);
        if (!self) return FALSE;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return self->HostWndProc(msg, wParam, lParam);
}

LRESULT App::HostWndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        Log("app: TaskbarCreated received, re-adding tray icon");
        trayAdded_ = false;
        AddTrayIcon(false);
        return 0;
    }

    switch (msg) {
        case WM_HOTKEY:
            OnHotkey(static_cast<int>(wParam));
            return 0;

        case WM_APP_TRAY: {
            const UINT event = static_cast<UINT>(lParam);
            if (event == WM_LBUTTONUP) {
                ToggleControlsFromTray();
            } else if (event == WM_RBUTTONUP || event == WM_CONTEXTMENU) {
                ShowTrayMenu();
            }
            return 0;
        }

        case WM_APP_ACTIVATE:
            if (!visible_) {
                SetVisible(true);
            }
            if (!interactive_) {
                SetInteractive(true);
            }
            for (auto& pane : panes_) {
                pane->BringToTop();
                pane->RequestRender();
            }
            return 0;

        case WM_TIMER:
            if (wParam == kTimerTrayRetry) {
                if (trayAdded_) {
                    KillTimer(host_, kTimerTrayRetry);
                } else {
                    AddTrayIcon(firstRun_ && !balloonShown_);
                }
                return 0;
            }
            if (wParam == kTimerPointer) {
                TickPointerModes();
                return 0;
            }
            break;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam && initialized_) {
                SyncRectsFromWindows();
                settings_.interactive = interactive_;
                SaveSettings(settings_);
            }
            return 0;

        case WM_CLOSE:
            Shutdown();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(host_, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Panes
// ---------------------------------------------------------------------------

RECT App::DefaultPaneRect() const {
    POINT cursor{};
    HMONITOR monitor = nullptr;
    if (GetCursorPos(&cursor)) {
        monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    }
    if (!monitor) {
        monitor = PrimaryMonitor();
    }
    const RECT work = MonitorWorkArea(monitor);
    const float scale = DpiScale(DpiForMonitorSafe(monitor));
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;

    int w = LRound(860.0f * scale);
    int h = LRound(540.0f * scale);
    w = std::min(w, workW * 85 / 100);
    h = std::min(h, workH * 80 / 100);
    w = std::max(w, std::min(LRound(kMinPaneWidthDip * scale), workW));
    h = std::max(h, std::min(LRound(kMinPaneHeightDip * scale), workH));

    const int cascade = static_cast<int>(panes_.size() % 5) * LRound(34.0f * scale);
    const int left = std::clamp<int>(work.left + (workW - w) / 2 + cascade, work.left, work.right - w);
    const int top = std::clamp<int>(work.top + (workH - h) / 2 + cascade, work.top, work.bottom - h);
    return RECT{left, top, left + w, top + h};
}

RECT App::ClampPaneRectToBestMonitor(const RECT& rect) const {
    struct Ctx {
        RECT target{};
        HMONITOR best = nullptr;
        long long bestArea = -1;
        long long bestDistance = LLONG_MAX;
    } ctx;
    ctx.target = rect;

    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(monitor, &mi)) return TRUE;
            RECT intersection{};
            IntersectRect(&intersection, &c->target, &mi.rcWork);
            const long long area = RectArea(intersection);
            const POINT targetCenter{(c->target.left + c->target.right) / 2, (c->target.top + c->target.bottom) / 2};
            const long long distance = DistanceToRectSquared(targetCenter, mi.rcWork);
            if (area > c->bestArea || (area == c->bestArea && distance < c->bestDistance)) {
                c->bestArea = area;
                c->bestDistance = distance;
                c->best = monitor;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));

    if (!ctx.best) {
        return rect;
    }
    const RECT work = MonitorWorkArea(ctx.best);
    const float scale = DpiScale(DpiForMonitorSafe(ctx.best));
    return ClampRectToWork(rect, work, LRound(kMinPaneWidthDip * scale), LRound(kMinPaneHeightDip * scale));
}

bool App::AddPaneAt(const RECT& rect, bool interactive, std::wstring& error) {
    const int id = nextPaneId_++;
    auto pane = std::make_unique<PaneWindow>(*this, gpu_, id);
    std::wstring paneError;
    if (!pane->Create(rect, interactive, paneError)) {
        error = paneError;
        return false;
    }
    if (dodgeMode_) {
        pane->SetDodgeMode(true);
    }
    if (peekMode_) {
        pane->SetPeekMode(true);
    }
    panes_.push_back(std::move(pane));
    return true;
}

bool App::AddPaneDefault(std::wstring& error) {
    if (panes_.size() >= static_cast<size_t>(kMaxPanes)) {
        return true;
    }
    if (!visible_) {
        SetVisible(true);
    }
    if (!interactive_) {
        SetInteractive(true);
    }
    const RECT rect = DefaultPaneRect();
    if (!AddPaneAt(rect, true, error)) {
        return false;
    }
    OnPaneRectChanged();
    UpdateTrayTooltip();
    SyncControls();
    return true;
}

void App::RemovePane(PaneWindow* pane) {
    if (!pane || panes_.size() <= 1) {
        return;
    }
    const auto it = std::find_if(panes_.begin(), panes_.end(), [pane](const std::unique_ptr<PaneWindow>& p) { return p.get() == pane; });
    if (it == panes_.end()) {
        return;
    }
    if (sourcePane_ == pane) {
        sourcePane_ = nullptr;
    }
    (*it)->Destroy();
    panes_.erase(it);
    OnPaneRectChanged();
    UpdateTrayTooltip();
    SyncControls();
}

void App::CollectOtherPaneRects(const PaneWindow* exclude, std::vector<RECT>& out) const {
    for (const auto& pane : panes_) {
        if (pane.get() == exclude || !pane->IsVisible()) {
            continue;
        }
        out.push_back(pane->Rect());
    }
}

void App::SetInteractive(bool interactive) {
    if (interactive_ == interactive) {
        return;
    }
    interactive_ = interactive;
    settings_.interactive = interactive;
    for (auto& pane : panes_) {
        pane->SetInteractive(interactive);
    }
    if (interactive_ && visible_) {
        for (auto& pane : panes_) {
            pane->BringToTop();
        }
    }
    UpdateTrayTooltip();
    PersistSettings();
    SyncControls();
    Log("app: interactive=%d", interactive_ ? 1 : 0);
}

void App::SetVisible(bool visible) {
    if (visible_ == visible) {
        return;
    }
    visible_ = visible;
    for (auto& pane : panes_) {
        pane->SetVisible(visible);
    }
    if (visible_) {
        for (auto& pane : panes_) {
            pane->BringToTop();
        }
        for (auto& pane : panes_) {
            pane->RequestRender();
        }
    }
    UpdateTrayTooltip();
    SyncControls();
    Log("app: visible=%d", visible_ ? 1 : 0);
}

void App::OnPaneRectChanged() {
    PersistSettings();
}

// ---------------------------------------------------------------------------
// Hotkeys
// ---------------------------------------------------------------------------

void App::RegisterHotkeys() {
    hotkeysRegistered_[HK_TOGGLE_INTERACTIVE - 1] =
        RegisterHotKey(host_, HK_TOGGLE_INTERACTIVE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L') != FALSE;
    hotkeysRegistered_[HK_TOGGLE_VISIBLE - 1] =
        RegisterHotKey(host_, HK_TOGGLE_VISIBLE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H') != FALSE;
    hotkeysRegistered_[HK_NEW_PANE - 1] =
        RegisterHotKey(host_, HK_NEW_PANE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N') != FALSE;
    hotkeysRegistered_[HK_TOGGLE_DODGE - 1] =
        RegisterHotKey(host_, HK_TOGGLE_DODGE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D') != FALSE;
    hotkeysRegistered_[HK_TOGGLE_PEEK - 1] =
        RegisterHotKey(host_, HK_TOGGLE_PEEK, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P') != FALSE;
    Log("app: hotkeys L=%d H=%d N=%d D=%d P=%d", hotkeysRegistered_[0], hotkeysRegistered_[1], hotkeysRegistered_[2],
        hotkeysRegistered_[3], hotkeysRegistered_[4]);
}

void App::UnregisterHotkeys() {
    if (!host_) {
        return;
    }
    for (int i = 0; i < kHotkeyCount; ++i) {
        if (hotkeysRegistered_[i]) {
            UnregisterHotKey(host_, i + 1);
            hotkeysRegistered_[i] = false;
        }
    }
}

void App::OnHotkey(int id) {
    switch (id) {
        case HK_TOGGLE_INTERACTIVE:
            if (!visible_) {
                SetVisible(true);
                SetInteractive(true);
            } else {
                SetInteractive(!interactive_);
            }
            break;

        case HK_TOGGLE_VISIBLE:
            SetVisible(!visible_);
            break;

        case HK_NEW_PANE: {
            std::wstring error;
            if (!AddPaneDefault(error)) {
                MessageBoxW(nullptr, error.c_str(), kAppName, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
            }
            break;
        }

        case HK_TOGGLE_DODGE:
            SetDodgeMode(!dodgeMode_);
            break;

        case HK_TOGGLE_PEEK:
            SetPeekMode(!peekMode_);
            break;

        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Visible controls panel
// ---------------------------------------------------------------------------

void App::SyncControls() {
    ControlsState state;
    state.blur = std::clamp(settings_.blur, kMinBlurDip, kMaxBlurDip);
    state.style = settings_.style;
    state.interactive = interactive_;
    state.panesVisible = visible_;
    state.startWithWindows = startWithWindows_;
    state.paneCount = static_cast<int>(panes_.size());
    state.canRemovePane = sourcePane_ != nullptr && panes_.size() > 1;
    state.dodge = dodgeMode_;
    state.peek = peekMode_;
    state.peekRadius = std::clamp(settings_.peekRadius, kMinPeekRadiusDip, kMaxPeekRadiusDip);
    controls_.Sync(state);
    if (controls_.IsOpen()) {
        controls_.BringToTop();
    }
}

void App::UpdatePointerTimer() {
    if (!host_) {
        return;
    }
    const bool want = initialized_ && (dodgeMode_ || peekMode_);
    if (want) {
        if (!pointerTimerRunning_) {
            lastPointerTick_ = GetTickCount64();
            SetTimer(host_, kTimerPointer, 12, nullptr);
            pointerTimerRunning_ = true;
        }
    } else if (pointerTimerRunning_) {
        KillTimer(host_, kTimerPointer);
        pointerTimerRunning_ = false;
    }
}

void App::SetDodgeMode(bool dodge) {
    // Dodge and Peek are mutually exclusive: enabling one switches the other off.
    if (dodge && peekMode_) {
        SetPeekMode(false);
    }
    if (dodgeMode_ == dodge) {
        return;
    }
    dodgeMode_ = dodge;
    settings_.dodge = dodge;
    for (auto& pane : panes_) {
        pane->SetDodgeMode(dodge);
    }
    UpdatePointerTimer();
    if (dodge) {
        TickPointerModes();
    }
    UpdateTrayTooltip();
    PersistSettings();
    SyncControls();
    Log("app: dodge=%d peek=%d", dodgeMode_ ? 1 : 0, peekMode_ ? 1 : 0);
}

void App::SetPeekMode(bool peek) {
    // Dodge and Peek are mutually exclusive: enabling one switches the other off.
    if (peek && dodgeMode_) {
        SetDodgeMode(false);
    }
    if (peekMode_ == peek) {
        return;
    }
    peekMode_ = peek;
    settings_.peek = peek;
    for (auto& pane : panes_) {
        pane->SetPeekMode(peek);
    }
    UpdatePointerTimer();
    if (peek) {
        TickPointerModes();
    }
    UpdateTrayTooltip();
    PersistSettings();
    SyncControls();
    Log("app: peek=%d radius=%d dodge=%d", peekMode_ ? 1 : 0, settings_.peekRadius, dodgeMode_ ? 1 : 0);
}

void App::TickPointerModes() {
    if (!initialized_ || (!dodgeMode_ && !peekMode_)) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    float dt = static_cast<float>(now - lastPointerTick_) / 1000.0f;
    lastPointerTick_ = now;
    dt = std::clamp(dt, 0.004f, 0.05f);

    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        return;
    }
    const bool panelOpen = controls_.IsOpen();
    if (visible_) {
        // Dodge pauses while the controls panel is open; peek keeps following
        // the cursor so the radius slider previews live.
        if (dodgeMode_ && !panelOpen) {
            for (auto& pane : panes_) {
                pane->TickDodge(cursor, dt);
            }
        }
        if (peekMode_) {
            for (auto& pane : panes_) {
                pane->TickPeek(cursor);
            }
        }
    }
}

void App::OpenControls(PaneWindow* sourcePane, const RECT* buttonAnchor, const POINT* cursorAnchor) {
    if (controls_.IsOpen()) {
        const bool sameButton = buttonAnchor != nullptr && sourcePane != nullptr && sourcePane == sourcePane_;
        controls_.Hide(true);
        if (sameButton) {
            return;
        }
    }

    sourcePane_ = sourcePane;
    if (sourcePane_) {
        sourcePane_->SetMenuButtonActive(true);
    }
    SyncControls();

    if (buttonAnchor && sourcePane_) {
        controls_.ShowAnchoredToButton(*buttonAnchor, sourcePane_->Dpi());
    } else {
        POINT pt{};
        if (cursorAnchor) {
            pt = *cursorAnchor;
        } else {
            GetCursorPos(&pt);
        }
        const HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        controls_.ShowAnchoredToCursor(pt, DpiForMonitorSafe(monitor));
    }
}

void App::ToggleControlsFromTray() {
    if (controls_.IsOpen()) {
        controls_.Hide(true);
        return;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    OpenControls(nullptr, nullptr, &cursor);
}

void App::ShowPaneMenu(PaneWindow* pane) {
    if (!pane) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    OpenControls(pane, nullptr, &cursor);
}

void App::OnPaneMenuButtonClicked(PaneWindow* pane) {
    if (!pane) return;
    const RECT button = pane->MenuButtonRect();
    OpenControls(pane, &button, nullptr);
}

void App::OnControlsBlurChanged(int blurDip, bool commit) {
    const int value = std::clamp(blurDip, kMinBlurDip, kMaxBlurDip);
    const bool changed = settings_.blur != value;
    settings_.blur = value;
    if (changed) {
        for (auto& pane : panes_) {
            pane->RequestRender();
        }
    }
    if (commit) {
        PersistSettings();
    }
    SyncControls();
}

void App::OnControlsStyleChanged(int styleIndex) {
    if (styleIndex < 0 || styleIndex >= kStyleCount) {
        return;
    }
    settings_.style = static_cast<GlassStyle>(styleIndex);
    ApplyLookAndSave();
    Log("app: style=%d", styleIndex);
}

void App::OnControlsToggleLock() {
    SetInteractive(!interactive_);
}

void App::OnControlsNewPane() {
    std::wstring error;
    if (!AddPaneDefault(error)) {
        MessageBoxW(nullptr, error.c_str(), kAppName, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
    }
}

void App::OnControlsRemovePane() {
    if (!sourcePane_ || panes_.size() <= 1) {
        return;
    }
    PaneWindow* removed = sourcePane_;
    sourcePane_ = nullptr;
    RemovePane(removed);
}

void App::OnControlsToggleVisible() {
    SetVisible(!visible_);
}

void App::OnControlsToggleStartup() {
    ToggleStartWithWindows();
    SyncControls();
}

void App::OnControlsToggleDodge() {
    SetDodgeMode(!dodgeMode_);
}

void App::OnControlsTogglePeek() {
    SetPeekMode(!peekMode_);
}

void App::OnControlsPeekRadiusChanged(int radiusDip, bool commit) {
    const int value = std::clamp(radiusDip, kMinPeekRadiusDip, kMaxPeekRadiusDip);
    const bool changed = settings_.peekRadius != value;
    settings_.peekRadius = value;
    if (changed) {
        for (auto& pane : panes_) {
            pane->RequestRender();
        }
    }
    if (commit) {
        PersistSettings();
    }
    SyncControls();
}

void App::OnDodgeBadgeClicked() {
    if (dodgeMode_) {
        SetDodgeMode(false);
    }
}

void App::OnControlsAbout() {
    ShowAbout();
}

void App::OnControlsExit() {
    Shutdown();
}

void App::OnControlsHidden() {
    PaneWindow* previous = sourcePane_;
    sourcePane_ = nullptr;
    if (previous) {
        previous->SetMenuButtonActive(false);
    }
    lastPointerTick_ = GetTickCount64();
    PersistSettings();
}

// ---------------------------------------------------------------------------
// Tray context menu (right click)
// ---------------------------------------------------------------------------

HMENU App::BuildMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return nullptr;
    }

    AppendMenuW(menu, MF_STRING, IDM_OPEN_CONTROLS, L"Open controls...");
    SetMenuDefaultItem(menu, IDM_OPEN_CONTROLS, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (interactive_ ? MF_CHECKED : 0), IDM_TOGGLE_INTERACTIVE,
                L"Adjust panes (move && resize)\tCtrl+Alt+L");
    AppendMenuW(menu, MF_STRING | (visible_ ? MF_CHECKED : 0), IDM_TOGGLE_VISIBLE, L"Show panes\tCtrl+Alt+H");
    AppendMenuW(menu, MF_STRING, IDM_NEW_PANE, L"New pane\tCtrl+Alt+N");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU styleMenu = CreatePopupMenu();
    for (int i = 0; i < kStyleCount; ++i) {
        const StyleInfo& info = StyleInfoByIndex(i);
        AppendMenuW(styleMenu, MF_STRING | (static_cast<int>(settings_.style) == i ? MF_CHECKED : 0),
                    IDM_STYLE_FIRST + static_cast<UINT>(i), info.name);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu), L"Glass style");
    AppendMenuW(menu, MF_STRING | (dodgeMode_ ? MF_CHECKED : 0), IDM_TOGGLE_DODGE, L"Dodge mouse\tCtrl+Alt+D");
    AppendMenuW(menu, MF_STRING | (peekMode_ ? MF_CHECKED : 0), IDM_TOGGLE_PEEK, L"Peek around mouse\tCtrl+Alt+P");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (startWithWindows_ ? MF_CHECKED : 0), IDM_START_WITH_WINDOWS, L"Start with Windows");
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"About && hotkeys...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit ScreenBlur");
    return menu;
}

void App::ShowTrayMenu() {
    if (shuttingDown_ || !initialized_) {
        return;
    }

    POINT cursor{};
    GetCursorPos(&cursor);

    HWND owner = host_;
    if (visible_ && !panes_.empty()) {
        owner = panes_.front()->Hwnd();
    }

    HMENU menu = BuildMenu();
    if (!menu) {
        return;
    }

    // Required so the popup menu dismisses when clicking elsewhere.
    SetForegroundWindow(owner);
    const UINT cmd = static_cast<UINT>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, cursor.x, cursor.y,
                                                       owner, nullptr));
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd != 0) {
        ExecuteCommand(cmd);
    }
}

void App::ExecuteCommand(UINT cmd) {
    if (cmd >= IDM_STYLE_FIRST && cmd < IDM_STYLE_FIRST + static_cast<UINT>(kStyleCount)) {
        settings_.style = static_cast<GlassStyle>(cmd - IDM_STYLE_FIRST);
        ApplyLookAndSave();
        Log("app: style=%d", static_cast<int>(settings_.style));
        return;
    }

    switch (cmd) {
        case IDM_OPEN_CONTROLS: {
            POINT cursor{};
            GetCursorPos(&cursor);
            OpenControls(nullptr, nullptr, &cursor);
            break;
        }

        case IDM_TOGGLE_INTERACTIVE:
            SetInteractive(!interactive_);
            break;

        case IDM_TOGGLE_VISIBLE:
            SetVisible(!visible_);
            break;

        case IDM_NEW_PANE: {
            std::wstring error;
            if (!AddPaneDefault(error)) {
                MessageBoxW(nullptr, error.c_str(), kAppName, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
            }
            break;
        }

        case IDM_START_WITH_WINDOWS:
            ToggleStartWithWindows();
            break;

        case IDM_TOGGLE_DODGE:
            SetDodgeMode(!dodgeMode_);
            break;

        case IDM_TOGGLE_PEEK:
            SetPeekMode(!peekMode_);
            break;

        case IDM_ABOUT:
            ShowAbout();
            break;

        case IDM_EXIT:
            Shutdown();
            break;

        default:
            break;
    }
}

void App::ApplyLookAndSave() {
    for (auto& pane : panes_) {
        pane->RequestRender();
    }
    PersistSettings();
    SyncControls();
}

// ---------------------------------------------------------------------------
// Tray icon
// ---------------------------------------------------------------------------

std::wstring App::BuildTrayTip() const {
    if (!visible_) {
        if (dodgeMode_) {
            return L"ScreenBlur - panes hidden (dodge on). Ctrl+Alt+D turns dodge off; click for controls.";
        }
        if (peekMode_) {
            return L"ScreenBlur - panes hidden (peek on). Ctrl+Alt+P turns peek off; click for controls.";
        }
        return L"ScreenBlur - panes hidden. Click for controls, or press Ctrl+Alt+H to show panes.";
    }
    if (dodgeMode_) {
        if (interactive_) {
            return L"ScreenBlur - Dodge ON (click its badge or press Ctrl+Alt+D to turn off). Click for controls.";
        }
        return L"ScreenBlur - Locked + dodge ON. Ctrl+Alt+D turns dodge off; click for controls.";
    }
    if (peekMode_) {
        if (interactive_) {
            return L"ScreenBlur - Peek ON (Ctrl+Alt+P turns off). Move the pointer over a pane to unblur it.";
        }
        return L"ScreenBlur - Locked + Peek ON. Ctrl+Alt+P turns peek off; click for controls.";
    }
    if (interactive_) {
        return L"ScreenBlur - Adjust mode. Click for controls; drag to move, edges to resize. Ctrl+Alt+L locks.";
    }
    return L"ScreenBlur - Locked (click-through). Click for controls, or press Ctrl+Alt+L to adjust panes.";
}

void App::AddTrayIcon(bool showBalloon) {
    if (!host_) {
        return;
    }
    tray_ = NOTIFYICONDATAW{};
    tray_.cbSize = sizeof(tray_);
    tray_.hWnd = host_;
    tray_.uID = kTrayIconId;
    tray_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray_.uCallbackMessage = WM_APP_TRAY;
    tray_.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_APP));

    const std::wstring tip = BuildTrayTip();
    wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);

    if (!Shell_NotifyIconW(NIM_ADD, &tray_)) {
        trayAdded_ = false;
        Log("app: Shell_NotifyIcon(NIM_ADD) failed, will retry");
        SetTimer(host_, kTimerTrayRetry, 2000, nullptr);
        return;
    }
    trayAdded_ = true;
    KillTimer(host_, kTimerTrayRetry);

    if (showBalloon) {
        NOTIFYICONDATAW balloon = tray_;
        balloon.uFlags = NIF_INFO;
        wcsncpy_s(balloon.szInfoTitle, L"ScreenBlur is ready", _TRUNCATE);
        wcsncpy_s(balloon.szInfo,
                  L"Drag the glass pane to move it, and drag its edges or corners to resize. Click Menu on the pane for blur, glass styles and more. Press Ctrl+Alt+L to lock it so clicks pass through.",
                  _TRUNCATE);
        balloon.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
        if (Shell_NotifyIconW(NIM_MODIFY, &balloon)) {
            balloonShown_ = true;
        }
    }
    Log("app: tray icon added (balloon=%d)", showBalloon ? 1 : 0);
}

void App::RemoveTrayIcon() {
    if (host_) {
        KillTimer(host_, kTimerTrayRetry);
    }
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &tray_);
        trayAdded_ = false;
    }
}

void App::UpdateTrayTooltip() {
    if (!trayAdded_ || !host_) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = host_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;
    const std::wstring tip = BuildTrayTip();
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ---------------------------------------------------------------------------
// Startup registration
// ---------------------------------------------------------------------------

bool App::IsStartWithWindowsEnabled() const {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    const LONG rc = RegQueryValueExW(key, kRunValue, nullptr, &type, nullptr, &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t);
}

bool App::SetStartWithWindows(bool enable, std::wstring& error) {
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        error = Format(L"Could not open the Windows startup registry key (error %ld).", rc);
        return false;
    }
    if (enable) {
        std::wstring command = L"\"" + GetExePath() + L"\"";
        rc = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        error = Format(L"Could not update the Windows startup entry (error %ld).", rc);
        return false;
    }
    return true;
}

void App::ToggleStartWithWindows() {
    const bool enable = !startWithWindows_;
    std::wstring error;
    if (!SetStartWithWindows(enable, error)) {
        MessageBoxW(nullptr, error.c_str(), kAppName, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
    } else {
        startWithWindows_ = IsStartWithWindowsEnabled();
        SyncControls();
    }
    Log("app: startWithWindows=%d", startWithWindows_ ? 1 : 0);
}

void App::ShowAbout() {
    const std::wstring text =
        L"ScreenBlur " + std::wstring(kAppVersion) +
        L"\n\n"
        L"A pane of blurred glass that floats on top of your other apps and blurs whatever is behind it in real time.\n\n"
        L"While panes are adjustable (blue outline):\n"
        L"  - Drag inside a pane to move it.\n"
        L"  - Drag an edge or corner to resize it.\n"
        L"  - Hold Alt while dragging to turn off edge snapping.\n"
        L"  - Click Menu on the pane (or right-click the pane) to open these controls.\n\n"
        L"Mouse dodge mode:\n"
        L"  The pane's bottom edge floats just above the pointer. Moving the pointer up\n"
        L"  shrinks the pane; moving it down lets the pane extend again. Leaving the\n"
        L"  pane's columns restores its full height.\n"
        L"  Turn dodge off by clicking the blue 'Dodge ON' badge on the pane,\n"
        L"  switching off Dodge mouse in these controls, or pressing Ctrl+Alt+D.\n\n"
        L"Peek mode:\n"
        L"  Unblurs a soft circle around the pointer wherever it rests over a pane.\n"
        L"  Switch it on with the Peek mode toggle or Ctrl+Alt+P, and set the radius\n"
        L"  with the slider in these controls. Peek and dodge are exclusive: turning\n"
        L"  one on switches the other off.\n\n"
        L"Global hotkeys:\n"
        L"  Ctrl+Alt+L   Adjust panes / lock (click-through)\n"
        L"  Ctrl+Alt+H   Show / hide panes\n"
        L"  Ctrl+Alt+N   Add another pane\n"
        L"  Ctrl+Alt+D   Toggle mouse dodge mode\n"
        L"  Ctrl+Alt+P   Toggle peek mode\n\n"
        L"Locked panes ignore the mouse completely, so you can keep typing and clicking in the app underneath. "
        L"Left-click the tray icon to reopen these controls, or right-click it for quick commands.\n\n"
        L"Settings are saved in %APPDATA%\\ScreenBlur\\settings.ini.";
    MessageBoxW(nullptr, text.c_str(), L"About ScreenBlur", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

void App::SyncRectsFromWindows() {
    settings_.panes.clear();
    for (const auto& pane : panes_) {
        if (pane->Hwnd()) {
            settings_.panes.push_back(PaneRect::FromRECT(pane->RestingRect()));
        }
    }
}

void App::PersistSettings() {
    if (!initialized_ || shuttingDown_) {
        return;
    }
    SyncRectsFromWindows();
    settings_.interactive = interactive_;
    SaveSettings(settings_);
}

}  // namespace sb
