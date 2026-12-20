#pragma once

#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <string>
#include <vector>

#include "common.h"
#include "gfx.h"
#include "pane.h"
#include "settings.h"
#include "ui.h"

namespace sb {

enum class InitResult {
    Ok,
    AlreadyRunning,
    Failed,
};

class App {
public:
    App();
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    InitResult Initialize(HINSTANCE instance, std::wstring& error);
    int Run();
    void Shutdown();

    const Settings& GetSettings() const { return settings_; }

    // Called by panes.
    void OnPaneRectChanged();
    void ShowPaneMenu(PaneWindow* pane);
    void OnPaneMenuButtonClicked(PaneWindow* pane);
    void CollectOtherPaneRects(const PaneWindow* exclude, std::vector<RECT>& out) const;

    // Called by the visible controls panel.
    void OnControlsBlurChanged(int blurDip, bool commit);
    void OnControlsStyleChanged(int styleIndex);
    void OnControlsToggleLock();
    void OnControlsNewPane();
    void OnControlsRemovePane();
    void OnControlsToggleVisible();
    void OnControlsToggleStartup();
    void OnControlsToggleDodge();
    void OnControlsTogglePeek();
    void OnControlsPeekRadiusChanged(int radiusDip, bool commit);
    void OnControlsAbout();
    void OnControlsExit();
    void OnControlsHidden();
    void OnDodgeBadgeClicked();

private:
    static LRESULT CALLBACK HostWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HostWndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateHostWindow(std::wstring& error);
    bool AddPaneAt(const RECT& rect, bool interactive, std::wstring& error);
    bool AddPaneDefault(std::wstring& error);
    void RemovePane(PaneWindow* pane);
    void SetInteractive(bool interactive);
    void SetVisible(bool visible);
    void OnHotkey(int id);

    RECT DefaultPaneRect() const;
    RECT ClampPaneRectToBestMonitor(const RECT& rect) const;

    void OpenControls(PaneWindow* sourcePane, const RECT* buttonAnchor, const POINT* cursorAnchor);
    void ToggleControlsFromTray();
    void SyncControls();
    void SetDodgeMode(bool dodge);
    void SetPeekMode(bool peek);
    void UpdatePointerTimer();
    void TickPointerModes();

    HMENU BuildMenu();
    void ShowTrayMenu();
    void ExecuteCommand(UINT cmd);
    void ApplyLookAndSave();

    void AddTrayIcon(bool showBalloon);
    void RemoveTrayIcon();
    void UpdateTrayTooltip();
    std::wstring BuildTrayTip() const;

    void RegisterHotkeys();
    void UnregisterHotkeys();

    bool IsStartWithWindowsEnabled() const;
    bool SetStartWithWindows(bool enable, std::wstring& error);
    void ToggleStartWithWindows();
    void ShowAbout();

    void SyncRectsFromWindows();
    void PersistSettings();

    HINSTANCE instance_ = nullptr;
    HWND host_ = nullptr;
    HANDLE instanceMutex_ = nullptr;

    GraphicsDevice gpu_;
    Settings settings_;
    std::vector<std::unique_ptr<PaneWindow>> panes_;
    int nextPaneId_ = 0;

    ControlPanel controls_;
    PaneWindow* sourcePane_ = nullptr;

    bool interactive_ = true;
    bool visible_ = true;
    bool dodgeMode_ = false;
    bool peekMode_ = false;
    bool initialized_ = false;
    bool shuttingDown_ = false;
    bool firstRun_ = false;
    bool balloonShown_ = false;
    bool startWithWindows_ = false;

    NOTIFYICONDATAW tray_{};
    bool trayAdded_ = false;
    UINT taskbarCreatedMsg_ = 0;
    ULONGLONG lastPointerTick_ = 0;
    bool pointerTimerRunning_ = false;

    static constexpr int kHotkeyCount = 5;
    bool hotkeysRegistered_[kHotkeyCount] = {false, false, false, false, false};
};

}  // namespace sb
