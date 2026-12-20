#include "settings.h"

#include <shlobj.h>

#include <algorithm>
#include <cwchar>

#include "common.h"

namespace sb {

namespace {

const StyleInfo kStyles[kStyleCount] = {
    // r, g, b, alpha, brightness
    {GlassStyle::Clear, L"Clear", 0.040f, 0.050f, 0.070f, 0.050f, 0.000f},
    {GlassStyle::Frost, L"Frost", 0.930f, 0.960f, 1.000f, 0.220f, 0.025f},
    {GlassStyle::Smoke, L"Smoke", 0.055f, 0.065f, 0.085f, 0.360f, -0.005f},
    {GlassStyle::Midnight, L"Midnight", 0.025f, 0.045f, 0.110f, 0.520f, -0.012f},
};

bool ParsePaneRect(const std::wstring& text, PaneRect& out) {
    int x = 0, y = 0, w = 0, h = 0;
    if (swscanf_s(text.c_str(), L"%d , %d , %d , %d", &x, &y, &w, &h) != 4) {
        return false;
    }
    if (w < 80 || h < 60 || w > 20000 || h > 20000) {
        return false;
    }
    out = PaneRect{x, y, w, h};
    return true;
}

}  // namespace

const StyleInfo& StyleInfoFor(GlassStyle style) {
    const int idx = std::clamp(static_cast<int>(style), 0, kStyleCount - 1);
    return kStyles[idx];
}

const StyleInfo& StyleInfoByIndex(int index) {
    return kStyles[std::clamp(index, 0, kStyleCount - 1)];
}

std::wstring GetSettingsDir() {
    PWSTR base = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &base)) && base) {
        dir = base;
        CoTaskMemFree(base);
    }
    if (dir.empty()) {
        wchar_t buffer[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH) > 0) {
            dir = buffer;
        } else {
            dir = L".";
        }
    }
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    dir += kAppName;
    return dir;
}

std::wstring GetSettingsPath() {
    return GetSettingsDir() + L"\\settings.ini";
}

bool LoadSettings(Settings& out) {
    out = Settings{};
    const std::wstring path = GetSettingsPath();
    if (!FileExists(path)) {
        return false;
    }

    out.blur = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"blur", out.blur, path.c_str())), kMinBlurDip, kMaxBlurDip);
    const int style = static_cast<int>(GetPrivateProfileIntW(L"General", L"style", static_cast<int>(out.style), path.c_str()));
    out.style = static_cast<GlassStyle>(std::clamp(style, 0, kStyleCount - 1));
    out.interactive = GetPrivateProfileIntW(L"General", L"interactive", 1, path.c_str()) != 0;
    out.dodge = GetPrivateProfileIntW(L"General", L"dodge", 0, path.c_str()) != 0;
    out.peek = GetPrivateProfileIntW(L"General", L"peek", 0, path.c_str()) != 0;
    if (out.dodge) {
        out.peek = false;  // the two pointer modes are mutually exclusive
    }
    out.peekRadius = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"peekRadius", kDefaultPeekRadiusDip, path.c_str())),
                                kMinPeekRadiusDip, kMaxPeekRadiusDip);
    out.cornerRadius = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"cornerRadius", out.cornerRadius, path.c_str())), 0, 40);

    const int count = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Panes", L"count", 0, path.c_str())), 0, kMaxPanes);
    out.panes.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const std::wstring key = L"pane" + std::to_wstring(i);
        wchar_t buffer[128]{};
        GetPrivateProfileStringW(L"Panes", key.c_str(), L"", buffer, static_cast<DWORD>(std::size(buffer)), path.c_str());
        PaneRect rect;
        if (ParsePaneRect(buffer, rect)) {
            out.panes.push_back(rect);
        }
    }
    return true;
}

bool SaveSettings(const Settings& settings) {
    const std::wstring dir = GetSettingsDir();
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    const std::wstring path = GetSettingsPath();

    // Rewrite the file so removed panes and comments do not linger.
    DeleteFileW(path.c_str());

    auto write = [&](const wchar_t* section, const wchar_t* key, const std::wstring& value) {
        WritePrivateProfileStringW(section, key, value.c_str(), path.c_str());
    };

    write(L"General", L"version", L"1");
    write(L"General", L"blur", std::to_wstring(std::clamp(settings.blur, kMinBlurDip, kMaxBlurDip)));
    write(L"General", L"style", std::to_wstring(std::clamp(static_cast<int>(settings.style), 0, kStyleCount - 1)));
    const bool dodge = settings.dodge;
    const bool peek = !dodge && settings.peek;
    write(L"General", L"interactive", settings.interactive ? L"1" : L"0");
    write(L"General", L"dodge", dodge ? L"1" : L"0");
    write(L"General", L"peek", peek ? L"1" : L"0");
    write(L"General", L"peekRadius",
          std::to_wstring(std::clamp(settings.peekRadius, kMinPeekRadiusDip, kMaxPeekRadiusDip)));
    write(L"General", L"cornerRadius", std::to_wstring(std::clamp(settings.cornerRadius, 0, 40)));

    const int count = std::min(static_cast<int>(settings.panes.size()), kMaxPanes);
    write(L"Panes", L"count", std::to_wstring(count));
    for (int i = 0; i < count; ++i) {
        const PaneRect& r = settings.panes[static_cast<size_t>(i)];
        const std::wstring key = L"pane" + std::to_wstring(i);
        const std::wstring value = Format(L"%d,%d,%d,%d", r.x, r.y, r.w, r.h);
        write(L"Panes", key.c_str(), value);
    }

    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

}  // namespace sb
