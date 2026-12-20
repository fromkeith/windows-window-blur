#pragma once

#include <windows.h>

#include <cstdarg>
#include <mutex>
#include <string>

namespace sb {

constexpr wchar_t kAppName[] = L"ScreenBlur";
constexpr wchar_t kAppVersion[] = L"1.0.0";
constexpr wchar_t kHostClass[] = L"ScreenBlurHost";
constexpr wchar_t kPaneClass[] = L"ScreenBlurPane";

// Pane window messages
constexpr UINT WM_APP_FRAME = WM_APP + 1;      // a new capture frame was copied
constexpr UINT WM_APP_RECAPTURE = WM_APP + 2;  // capture session closed / display changed
constexpr UINT WM_APP_RENDER = WM_APP + 3;     // repaint from cached capture
constexpr UINT WM_APP_ACTIVATE = WM_APP + 4;   // another instance asked us to show up

// Host window messages
constexpr UINT WM_APP_TRAY = WM_APP + 10;

constexpr int kMaxPanes = 8;
constexpr int kMinPaneWidthDip = 180;
constexpr int kMinPaneHeightDip = 120;

std::wstring Format(const wchar_t* fmt, ...);

// Diagnostics only: writes to the file named by SCREENBLUR_LOG (if set).
void Log(const char* fmt, ...);
void LogW(const wchar_t* fmt, ...);

std::wstring GetEnv(const wchar_t* name);
std::wstring GetExePath();
bool FileExists(const std::wstring& path);

int DpiForWindowSafe(HWND hwnd);
int DpiForMonitorSafe(HMONITOR monitor);
int DpiForSystemSafe();
float DpiScale(int dpi);

inline int LRound(float value) {
    return static_cast<int>(value >= 0.0f ? value + 0.5f : value - 0.5f);
}

}  // namespace sb
