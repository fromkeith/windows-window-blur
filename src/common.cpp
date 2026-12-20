#include "common.h"

#include <shellscalingapi.h>
#include <shlobj.h>

#include <cstdio>
#include <cwchar>
#include <share.h>
#include <vector>

namespace sb {

namespace {

std::mutex g_logMutex;
bool g_logInitialized = false;
FILE* g_logFile = nullptr;

FILE* GetLogFile() {
    if (!g_logInitialized) {
        g_logInitialized = true;
        std::wstring path = GetEnv(L"SCREENBLUR_LOG");
        if (!path.empty()) {
            g_logFile = _wfsopen(path.c_str(), L"a, ccs=UTF-8", _SH_DENYNO);
        }
    }
    return g_logFile;
}

void LogV(const wchar_t* text) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    OutputDebugStringW(text);
    OutputDebugStringW(L"\n");
    if (FILE* f = GetLogFile()) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fwprintf(f, L"[%02u:%02u:%02u.%03u] %ls\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, text);
        fflush(f);
    }
}

}  // namespace

std::wstring Format(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    const int needed = _vscwprintf(fmt, copy);
    va_end(copy);

    std::wstring out;
    if (needed > 0) {
        out.resize(static_cast<size_t>(needed));
        _vsnwprintf_s(out.data(), out.size() + 1, _TRUNCATE, fmt, args);
    }
    va_end(args);
    return out;
}

void Log(const char* fmt, ...) {
    char buffer[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf_s(buffer, sizeof(buffer), _TRUNCATE, fmt, args);
    va_end(args);

    wchar_t wide[2048];
    MultiByteToWideChar(CP_UTF8, 0, buffer, -1, wide, static_cast<int>(std::size(wide)));
    LogV(wide);
}

void LogW(const wchar_t* fmt, ...) {
    wchar_t buffer[2048];
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(buffer, sizeof(buffer) / sizeof(buffer[0]), _TRUNCATE, fmt, args);
    va_end(args);
    LogV(buffer);
}

std::wstring GetEnv(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring value(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    value.resize(written);
    return value;
}

std::wstring GetExePath() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0) {
            return {};
        }
        if (len < buffer.size() - 1) {
            return std::wstring(buffer.data(), len);
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

int DpiForWindowSafe(HWND hwnd) {
    if (hwnd) {
        const UINT dpi = GetDpiForWindow(hwnd);
        if (dpi != 0) {
            return static_cast<int>(dpi);
        }
    }
    return DpiForSystemSafe();
}

int DpiForMonitorSafe(HMONITOR monitor) {
    if (monitor) {
        UINT x = 96, y = 96;
        if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) && y != 0) {
            return static_cast<int>(y);
        }
    }
    return DpiForSystemSafe();
}

int DpiForSystemSafe() {
    const UINT dpi = GetDpiForSystem();
    return dpi != 0 ? static_cast<int>(dpi) : 96;
}

float DpiScale(int dpi) {
    return static_cast<float>(dpi) / 96.0f;
}

}  // namespace sb
