#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace sb {

enum class GlassStyle : int {
    Clear = 0,
    Frost = 1,
    Smoke = 2,
    Midnight = 3,
};

struct StyleInfo {
    GlassStyle id;
    const wchar_t* name;
    float r;
    float g;
    float b;
    float alpha;
    float brightness;
};

constexpr int kStyleCount = 4;
const StyleInfo& StyleInfoFor(GlassStyle style);
const StyleInfo& StyleInfoByIndex(int index);

struct BlurPreset {
    const wchar_t* name;
    int dip;
};

constexpr int kBlurPresetCount = 4;
// Continuous slider range in DIPs; the presets are just labelled ticks inside it.
constexpr int kMinBlurDip = 0;
constexpr int kMaxBlurDip = 64;
constexpr int kMinPeekRadiusDip = 24;
constexpr int kMaxPeekRadiusDip = 320;
constexpr int kDefaultPeekRadiusDip = 120;
inline constexpr BlurPreset kBlurPresets[kBlurPresetCount] = {
    {L"Light", 12},
    {L"Medium", 24},
    {L"Strong", 40},
    {L"Heavy", 64},
};

struct PaneRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    RECT ToRECT() const { return RECT{x, y, x + w, y + h}; }
    static PaneRect FromRECT(const RECT& r) { return PaneRect{r.left, r.top, r.right - r.left, r.bottom - r.top}; }
};

struct Settings {
    // Blur sigma in device-independent pixels (the glass always blurs at full resolution).
    int blur = 24;
    GlassStyle style = GlassStyle::Frost;
    bool interactive = true;
    bool dodge = false;     // never true at the same time as peek
    bool peek = false;
    int peekRadius = kDefaultPeekRadiusDip;
    int cornerRadius = 18;
    std::vector<PaneRect> panes;
};

std::wstring GetSettingsPath();
std::wstring GetSettingsDir();

// Returns true when an existing settings file was read. Missing settings are left at defaults.
bool LoadSettings(Settings& out);
bool SaveSettings(const Settings& settings);

}  // namespace sb
