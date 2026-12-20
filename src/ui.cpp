#include "ui.h"

#include <objidl.h>
#include <propidl.h>
#include <gdiplus.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#include "app.h"
#include "common.h"
#include "pane.h"

using namespace Gdiplus;

namespace sb {

namespace {

constexpr float kShadowDip = 22.0f;
constexpr float kContentWidthDip = 404.0f;
constexpr float kContentHeightDip = 580.0f;
constexpr float kPanelRadiusDip = 18.0f;

constexpr wchar_t kMenuButtonClass[] = L"ScreenBlurMenuButton";
constexpr wchar_t kDodgeBadgeClass[] = L"ScreenBlurDodgeBadge";
constexpr wchar_t kControlsClass[] = L"ScreenBlurControls";

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

void EnsureGdiplus() {
    static std::once_flag once;
    std::call_once(once, [] {
        GdiplusStartupInput input;
        ULONG_PTR token = 0;
        GdiplusStartup(&token, &input, nullptr);
    });
}

Color C(int r, int g, int b, int a = 255) {
    return Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b));
}

RectF RF(float x, float y, float w, float h) {
    return RectF(x, y, w, h);
}

RectF RF(const RECT& r) {
    return RectF(static_cast<float>(r.left), static_cast<float>(r.top), static_cast<float>(r.right - r.left),
                 static_cast<float>(r.bottom - r.top));
}

void AddRoundRect(GraphicsPath& path, float x, float y, float w, float h, float radius) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float r = std::max(0.0f, std::min(radius, std::min(w, h) * 0.5f));
    const float d = r * 2.0f;
    if (d <= 0.0f) {
        path.AddRectangle(RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRound(Graphics& g, float x, float y, float w, float h, float radius, const Color& color) {
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    SolidBrush brush(color);
    g.FillPath(&brush, &path);
}

void FillRoundGradient(Graphics& g, float x, float y, float w, float h, float radius, const Color& top, const Color& bottom) {
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    LinearGradientBrush brush(PointF(x, y), PointF(x, y + h), top, bottom);
    g.FillPath(&brush, &path);
}

void StrokeRound(Graphics& g, float x, float y, float w, float h, float radius, const Color& color, float width) {
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    Pen pen(color, width);
    g.DrawPath(&pen, &path);
}

void DrawTextIn(Graphics& g, const std::wstring& text, const Font& font, float x, float y, float w, float h, const Color& color,
                StringAlignment align) {
    StringFormat format;
    format.SetAlignment(align);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    format.SetTrimming(StringTrimmingNone);
    SolidBrush brush(color);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, RF(x, y, w, h), &format, &brush);
}

// Writes a debug preview of a premultiplied BGRA layer, composited over a
// checkerboard, as a 32-bit BMP. Only used when SCREENBLUR_SNAPSHOT_DIR is set.
void SaveLayerPreview(const std::wstring& dir, const wchar_t* prefix, const void* bits, int width, int height, int pitch,
                      unsigned index) {
    if (dir.empty() || !bits || width <= 0 || height <= 0) {
        return;
    }
    const std::wstring path = Format(L"%ls\\%ls_%03u.bmp", dir.c_str(), prefix, index);
    const int rowBytes = width * 4;
    std::vector<unsigned char> out(static_cast<size_t>(rowBytes) * static_cast<size_t>(height));
    const auto* src = static_cast<const unsigned char*>(bits);
    for (int y = 0; y < height; ++y) {
        const unsigned char* srcRow = src + static_cast<size_t>(y) * static_cast<size_t>(pitch);
        unsigned char* dstRow = out.data() + static_cast<size_t>(y) * static_cast<size_t>(rowBytes);
        for (int x = 0; x < width; ++x) {
            const bool light = (((x / 14) + (y / 14)) & 1) == 0;
            const int bgR = light ? 72 : 54;
            const int bgG = light ? 78 : 60;
            const int bgB = light ? 92 : 72;
            const int b = srcRow[x * 4 + 0];
            const int g = srcRow[x * 4 + 1];
            const int r = srcRow[x * 4 + 2];
            const int a = srcRow[x * 4 + 3];
            const int inv = 255 - a;
            dstRow[x * 4 + 0] = static_cast<unsigned char>(std::min(255, b + (bgB * inv + 127) / 255));
            dstRow[x * 4 + 1] = static_cast<unsigned char>(std::min(255, g + (bgG * inv + 127) / 255));
            dstRow[x * 4 + 2] = static_cast<unsigned char>(std::min(255, r + (bgR * inv + 127) / 255));
            dstRow[x * 4 + 3] = 255;
        }
    }

    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + static_cast<DWORD>(out.size());
    BITMAPINFOHEADER infoHeader{};
    infoHeader.biSize = sizeof(BITMAPINFOHEADER);
    infoHeader.biWidth = width;
    infoHeader.biHeight = height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 32;
    infoHeader.biCompression = BI_RGB;
    infoHeader.biSizeImage = static_cast<DWORD>(out.size());
    FILE* file = nullptr;
    _wfopen_s(&file, path.c_str(), L"wb");
    if (!file) {
        return;
    }
    std::fwrite(&fileHeader, sizeof(fileHeader), 1, file);
    std::fwrite(&infoHeader, sizeof(infoHeader), 1, file);
    for (int y = height - 1; y >= 0; --y) {
        std::fwrite(out.data() + static_cast<size_t>(y) * static_cast<size_t>(rowBytes), 1, static_cast<size_t>(rowBytes), file);
    }
    std::fclose(file);
}

void ForceForeground(HWND hwnd) {
    if (!hwnd) return;
    HWND foreground = GetForegroundWindow();
    if (foreground == hwnd) {
        SetFocus(hwnd);
        return;
    }
    const DWORD foregroundThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    const DWORD currentThread = GetCurrentThreadId();
    bool attached = false;
    if (foregroundThread && foregroundThread != currentThread) {
        attached = AttachThreadInput(currentThread, foregroundThread, TRUE) != FALSE;
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    if (attached) {
        AttachThreadInput(currentThread, foregroundThread, FALSE);
    }
}

RECT WorkAreaForMonitor(HMONITOR monitor) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (monitor && GetMonitorInfoW(monitor, &mi)) {
        return mi.rcWork;
    }
    RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &fallback, 0);
    return fallback;
}

void DrawGlassMark(Graphics& g, float x, float y, float size, float s) {
    FillRoundGradient(g, x, y, size, size, 10.0f * s, C(48, 100, 218), C(96, 210, 246));
    StrokeRound(g, x + 0.5f, y + 0.5f, size - 1.0f, size - 1.0f, 10.0f * s, C(255, 255, 255, 60), 1.0f * s);
    const float gx = x + size * 0.22f;
    const float gy = y + size * 0.28f;
    const float gw = size * 0.56f;
    const float gh = size * 0.42f;
    FillRound(g, gx, gy, gw, gh, 4.5f * s, C(242, 246, 255, 80));
    StrokeRound(g, gx, gy, gw, gh, 4.5f * s, C(255, 255, 255, 230), 1.4f * s);
    Pen glare(C(255, 255, 255, 130), 1.2f * s);
    glare.SetStartCap(LineCapRound);
    glare.SetEndCap(LineCapRound);
    g.DrawLine(&glare, gx + gw * 0.16f, gy + gh * 0.62f, gx + gw * 0.46f, gy + gh * 0.24f);
}

}  // namespace

// ===========================================================================
// PaneMenuButton
// ===========================================================================

PaneMenuButton::PaneMenuButton() = default;

PaneMenuButton::~PaneMenuButton() {
    Destroy();
}

bool PaneMenuButton::Create(App& app, PaneWindow& pane) {
    app_ = &app;
    pane_ = &pane;
    EnsureGdiplus();
    snapshotDir_ = GetEnv(L"SCREENBLUR_SNAPSHOT_DIR");

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kMenuButtonClass;
        wc.hCursor = nullptr;
        wc.hbrBackground = nullptr;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            Log("menu button: RegisterClassExW failed: %lu", GetLastError());
            return false;
        }
        registered = true;
    }

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;
    hwnd_ = CreateWindowExW(exStyle, kMenuButtonClass, L"ScreenBlurMenu", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                            GetModuleHandleW(nullptr), this);
    if (!hwnd_) {
        Log("menu button: CreateWindowExW failed: %lu", GetLastError());
        return false;
    }
    if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        Log("menu button: SetWindowDisplayAffinity failed: %lu", GetLastError());
    }
    return true;
}

void PaneMenuButton::Destroy() {
    if (hwnd_) {
        HWND hwnd = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(hwnd);
    }
    app_ = nullptr;
    pane_ = nullptr;
    shown_ = false;
}

void PaneMenuButton::SetActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    if (hwnd_ && shown_) {
        Render();
    }
}

void PaneMenuButton::UpdateFromPane(const RECT& paneRect, int dpi, bool paneVisible, bool interactive) {
    if (!hwnd_) return;
    paneVisible_ = paneVisible;
    interactive_ = interactive;
    dpi_ = std::max(48, dpi);
    const float s = DpiScale(dpi_);
    width_ = LRound(90.0f * s);
    height_ = LRound(32.0f * s);
    x_ = paneRect.right - LRound(12.0f * s) - width_;
    y_ = paneRect.top + LRound(12.0f * s);

    const bool show = paneVisible_ && interactive_;
    if (!show) {
        if (shown_) {
            ShowWindow(hwnd_, SW_HIDE);
            shown_ = false;
        }
        hovered_ = false;
        pressed_ = false;
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        return;
    }

    const bool wasShown = shown_;
    if (!wasShown) {
        hovered_ = false;
        pressed_ = false;
    }
    shown_ = true;
    // The pill is an independent topmost window. Re-assert the top of the
    // topmost band every time the pane moves/renders so it always sits above
    // the glass and real mouse clicks land on it rather than the pane.
    SetWindowPos(hwnd_, HWND_TOPMOST, x_, y_, width_, height_, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    const bool geometryChanged = x_ != lastX_ || y_ != lastY_ || width_ != lastW_ || height_ != lastH_;
    if (!wasShown || geometryChanged) {
        lastX_ = x_;
        lastY_ = y_;
        lastW_ = width_;
        lastH_ = height_;
        Render();
    }
}

void PaneMenuButton::Render() {
    if (!hwnd_ || width_ <= 0 || height_ <= 0) {
        return;
    }
    EnsureGdiplus();

    const int w = width_;
    const int h = height_;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        return;
    }
    HDC memDc = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBitmap = SelectObject(memDc, dib);

    {
        Bitmap bitmap(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));

        const float s = DpiScale(dpi_);
        const float radius = h * 0.5f;
        const bool hot = hovered_ || pressed_;

        const Color bgTop = active_ ? C(32, 56, 106, 244) : (hot ? C(34, 46, 68, 246) : C(20, 27, 40, 238));
        const Color bgBottom = active_ ? C(21, 39, 82, 244) : (hot ? C(24, 34, 52, 246) : C(13, 19, 30, 238));
        FillRoundGradient(g, 0.5f * s, 0.5f * s, w - 1.0f * s, h - 1.0f * s, radius, bgTop, bgBottom);
        const Color border = active_ ? C(96, 170, 255, 235) : (hot ? C(124, 186, 255, 185) : C(255, 255, 255, 44));
        StrokeRound(g, 0.5f * s, 0.5f * s, w - 1.0f * s, h - 1.0f * s, radius, border, std::max(1.0f, 1.1f * s));

        // Mixer/sliders glyph.
        const Color icon = (hot || active_) ? C(255, 255, 255, 255) : C(228, 237, 249, 240);
        Pen linePen(icon, std::max(1.2f, 1.55f * s));
        linePen.SetStartCap(LineCapRound);
        linePen.SetEndCap(LineCapRound);
        const float ix0 = 11.0f * s;
        const float ix1 = 25.0f * s;
        const float rowY[3] = {10.5f * s, 16.0f * s, 21.5f * s};
        const float knobX[3] = {18.6f * s, 13.4f * s, 20.6f * s};
        const float cy = h * 0.5f;
        for (int i = 0; i < 3; ++i) {
            const float y = cy - 16.0f * s + rowY[i];
            g.DrawLine(&linePen, ix0, y, ix1, y);
            SolidBrush knobBrush(icon);
            g.FillEllipse(&knobBrush, knobX[i] - 2.2f * s, y - 2.2f * s, 4.4f * s, 4.4f * s);
        }

        FontFamily family(L"Segoe UI");
        FontFamily semiFamily(L"Segoe UI Semibold");
        const bool hasSemi = semiFamily.IsAvailable();
        Font labelFont(hasSemi ? &semiFamily : &family, 12.2f * s, hasSemi ? FontStyleRegular : FontStyleBold, UnitPixel);
        DrawTextIn(g, L"Menu", labelFont, 30.0f * s, 0.0f, static_cast<float>(w) - 36.0f * s, static_cast<float>(h),
                   hot || active_ ? C(255, 255, 255) : C(235, 242, 251), StringAlignmentNear);
    }

    POINT dst{x_, y_};
    SIZE size{w, h};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screen, &dst, &size, memDc, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);

    if (!snapshotDir_.empty() && snapshotCount_ < 80) {
        SaveLayerPreview(snapshotDir_, L"menu", bits, w, h, w * 4, snapshotCount_++);
    }

    SelectObject(memDc, oldBitmap);
    DeleteDC(memDc);
    DeleteObject(dib);
}

LRESULT CALLBACK PaneMenuButton::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<PaneMenuButton*>(create->lpCreateParams);
        if (!self) return FALSE;
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    auto* self = reinterpret_cast<PaneMenuButton*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    const LRESULT result = self->WndProc(msg, wParam, lParam);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (self->hwnd_ == hwnd) {
            self->hwnd_ = nullptr;
        }
    }
    return result;
}

LRESULT PaneMenuButton::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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

        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;

        case WM_MOUSEMOVE: {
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
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hovered_ && !pressed_) {
                hovered_ = false;
                Render();
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (shown_) {
                pressed_ = true;
                hovered_ = true;
                SetCapture(hwnd_);
                Render();
            }
            return 0;

        case WM_LBUTTONUP: {
            if (!shown_) return 0;
            const bool wasPressed = pressed_;
            pressed_ = false;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            Render();
            if (wasPressed && app_ && pane_) {
                app_->OnPaneMenuButtonClicked(pane_);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (pressed_) {
                pressed_ = false;
                if (shown_) Render();
            }
            return 0;

        case WM_DESTROY:
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

// ===========================================================================
// DodgeBadge
// ===========================================================================

DodgeBadge::DodgeBadge() = default;

DodgeBadge::~DodgeBadge() {
    Destroy();
}

bool DodgeBadge::Create(App& app, PaneWindow& pane) {
    app_ = &app;
    pane_ = &pane;
    EnsureGdiplus();
    snapshotDir_ = GetEnv(L"SCREENBLUR_SNAPSHOT_DIR");

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kDodgeBadgeClass;
        wc.hCursor = nullptr;
        wc.hbrBackground = nullptr;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            Log("dodge badge: RegisterClassExW failed: %lu", GetLastError());
            return false;
        }
        registered = true;
    }

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;
    hwnd_ = CreateWindowExW(exStyle, kDodgeBadgeClass, L"ScreenBlurDodge", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                            GetModuleHandleW(nullptr), this);
    if (!hwnd_) {
        Log("dodge badge: CreateWindowExW failed: %lu", GetLastError());
        return false;
    }
    if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        Log("dodge badge: SetWindowDisplayAffinity failed: %lu", GetLastError());
    }
    return true;
}

void DodgeBadge::Destroy() {
    if (hwnd_) {
        HWND hwnd = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(hwnd);
    }
    app_ = nullptr;
    pane_ = nullptr;
    shown_ = false;
}

void DodgeBadge::UpdateFromPane(const RECT& paneRect, const RECT& menuRect, int dpi, bool paneVisible, bool interactive,
                                bool dodgeActive) {
    if (!hwnd_) return;
    interactive_ = interactive;
    dodgeActive_ = dodgeActive;
    paneVisible_ = paneVisible;
    dpi_ = std::max(48, dpi);

    const bool show = paneVisible_ && dodgeActive_;
    if (!show) {
        if (shown_) {
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            ShowWindow(hwnd_, SW_HIDE);
            shown_ = false;
        }
        hovered_ = false;
        pressed_ = false;
        lastX_ = INT_MIN;
        lastDodge_ = dodgeActive_;
        lastInteractive_ = interactive_;
        return;
    }

    const float s = DpiScale(dpi_);
    width_ = LRound((interactive_ ? 222.0f : 258.0f) * s);
    height_ = LRound(32.0f * s);
    x_ = paneRect.left + LRound(12.0f * s);
    y_ = paneRect.top + LRound(12.0f * s);
    if (interactive_) {
        // If the pane is too narrow for both pills side by side, tuck the badge
        // just under the Menu pill so the Menu pill always stays reachable.
        const int gap = LRound(8.0f * s);
        const int badgeRight = x_ + width_ + gap;
        if (menuRect.right > menuRect.left && badgeRight > menuRect.left) {
            y_ = menuRect.bottom + LRound(6.0f * s);
        }
    }

    const bool wasShown = shown_;
    const bool interactiveChanged = interactive_ != lastInteractive_;
    const bool modeChanged = dodgeActive_ != lastDodge_;
    if (!wasShown) {
        hovered_ = false;
        pressed_ = false;
    }
    shown_ = true;

    const bool wantClickThrough = !interactive_;
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    const bool currentlyClickThrough = (exStyle & WS_EX_TRANSPARENT) != 0;
    bool exChanged = false;
    if (currentlyClickThrough != wantClickThrough) {
        if (wantClickThrough) {
            exStyle |= WS_EX_TRANSPARENT;
        } else {
            exStyle &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
        }
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle);
        clickThrough_ = wantClickThrough;
        exChanged = true;
    }

    UINT flags = SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER;
    if (exChanged) {
        flags |= SWP_FRAMECHANGED;
    }
    // Unchanged most of the time while dodging: a cheap z-order raise keeps the
    // badge above the glass without redrawing its layered bitmap.
    SetWindowPos(hwnd_, HWND_TOPMOST, x_, y_, width_, height_, flags);

    const bool geometryChanged = x_ != lastX_ || y_ != lastY_ || width_ != lastW_ || height_ != lastH_ || interactiveChanged ||
                                 modeChanged;
    if (!wasShown || geometryChanged || exChanged) {
        lastX_ = x_;
        lastY_ = y_;
        lastW_ = width_;
        lastH_ = height_;
        lastInteractive_ = interactive_;
        lastDodge_ = dodgeActive_;
        Render();
    }
}

void DodgeBadge::Render() {
    if (!hwnd_ || width_ <= 0 || height_ <= 0) {
        return;
    }
    EnsureGdiplus();

    const int w = width_;
    const int h = height_;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        return;
    }
    HDC memDc = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBitmap = SelectObject(memDc, dib);

    {
        Bitmap bitmap(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));

        const float s = DpiScale(dpi_);
        const float radius = h * 0.5f;
        const bool hot = interactive_ && (hovered_ || pressed_);
        const Color top = hot ? C(42, 78, 138, 248) : C(30, 58, 106, 244);
        const Color bottom = hot ? C(26, 52, 98, 248) : C(18, 38, 74, 244);
        FillRoundGradient(g, 0.5f * s, 0.5f * s, w - 1.0f * s, h - 1.0f * s, radius, top, bottom);
        StrokeRound(g, 0.5f * s, 0.5f * s, w - 1.0f * s, h - 1.0f * s, radius,
                    hot ? C(168, 218, 255, 245) : C(110, 182, 255, 215), std::max(1.0f, 1.2f * s));

        const float cy = h * 0.5f;
        // Little "dodge" indicator: glowing dot.
        const float dotX = 14.5f * s;
        {
            SolidBrush glow(C(110, 186, 255, 70));
            g.FillEllipse(&glow, dotX - 6.0f * s, cy - 6.0f * s, 12.0f * s, 12.0f * s);
            SolidBrush dot(C(124, 196, 255));
            g.FillEllipse(&dot, dotX - 3.2f * s, cy - 3.2f * s, 6.4f * s, 6.4f * s);
        }

        FontFamily family(L"Segoe UI");
        FontFamily semiFamily(L"Segoe UI Semibold");
        const bool hasSemi = semiFamily.IsAvailable();
        Font labelFont(hasSemi ? &semiFamily : &family, 11.6f * s, hasSemi ? FontStyleRegular : FontStyleBold, UnitPixel);
        const std::wstring text = interactive_ ? L"Dodge ON  ·  click to turn off" : L"Dodge ON  ·  Ctrl+Alt+D to turn off";
        DrawTextIn(g, text, labelFont, 26.0f * s, 0.0f, static_cast<float>(w) - 34.0f * s, static_cast<float>(h),
                   hot ? C(255, 255, 255) : C(232, 243, 255), StringAlignmentNear);
    }

    POINT dst{x_, y_};
    SIZE size{w, h};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screen, &dst, &size, memDc, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);

    if (!snapshotDir_.empty() && snapshotCount_ < 40) {
        SaveLayerPreview(snapshotDir_, L"dodge", bits, w, h, w * 4, snapshotCount_++);
    }

    SelectObject(memDc, oldBitmap);
    DeleteDC(memDc);
    DeleteObject(dib);
}

LRESULT CALLBACK DodgeBadge::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<DodgeBadge*>(create->lpCreateParams);
        if (!self) return FALSE;
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    auto* self = reinterpret_cast<DodgeBadge*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    const LRESULT result = self->WndProc(msg, wParam, lParam);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (self->hwnd_ == hwnd) {
            self->hwnd_ = nullptr;
        }
    }
    return result;
}

LRESULT DodgeBadge::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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

        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;

        case WM_MOUSEMOVE:
            if (interactive_ && shown_ && !hovered_) {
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
            return 0;

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hovered_ && !pressed_) {
                hovered_ = false;
                Render();
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (interactive_ && shown_) {
                pressed_ = true;
                hovered_ = true;
                SetCapture(hwnd_);
                Render();
            }
            return 0;

        case WM_LBUTTONUP: {
            if (!interactive_ || !shown_) return 0;
            const bool wasPressed = pressed_;
            pressed_ = false;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            if (shown_) Render();
            if (wasPressed && app_) {
                app_->OnDodgeBadgeClicked();
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (pressed_) {
                pressed_ = false;
                if (shown_) Render();
            }
            return 0;

        case WM_DESTROY:
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

// ===========================================================================
// ControlPanel
// ===========================================================================

ControlPanel::ControlPanel() = default;

ControlPanel::~ControlPanel() {
    Destroy();
}

bool ControlPanel::Create(App& app, HINSTANCE instance) {
    app_ = &app;
    instance_ = instance;
    EnsureGdiplus();
    snapshotDir_ = GetEnv(L"SCREENBLUR_SNAPSHOT_DIR");

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = instance;
        wc.lpszClassName = kControlsClass;
        wc.hCursor = nullptr;
        wc.hbrBackground = nullptr;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            Log("controls: RegisterClassExW failed: %lu", GetLastError());
            return false;
        }
        registered = true;
    }

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED;
    hwnd_ = CreateWindowExW(exStyle, kControlsClass, L"ScreenBlurControls", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance,
                            this);
    if (!hwnd_) {
        Log("controls: CreateWindowExW failed: %lu", GetLastError());
        return false;
    }
    if (!SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        Log("controls: SetWindowDisplayAffinity failed: %lu", GetLastError());
    }
    return true;
}

void ControlPanel::Destroy() {
    if (hwnd_) {
        HWND hwnd = hwnd_;
        visible_ = false;
        suppressDeactivate_ = true;
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        hwnd_ = nullptr;
        DestroyWindow(hwnd);
    }
    app_ = nullptr;
}

bool ControlPanel::IsOpen() const {
    return hwnd_ && visible_ && IsWindowVisible(hwnd_);
}

SIZE ControlPanel::WindowSizeForDpi(int dpi) const {
    const Layout layout = ComputeLayout(dpi);
    return SIZE{layout.winW, layout.winH};
}

ControlPanel::Layout ControlPanel::ComputeLayout(int dpi) const {
    const float s = DpiScale(std::max(48, dpi));
    Layout L;
    L.scale = s;
    const float widthDip = kContentWidthDip + 2.0f * kShadowDip;
    const float heightDip = kContentHeightDip + 2.0f * kShadowDip;
    L.ox = kShadowDip * s;
    L.oy = kShadowDip * s;
    L.winW = std::max(1, LRound(widthDip * s));
    L.winH = std::max(1, LRound(heightDip * s));

    auto R = [&](float x, float y, float w, float h) -> RECT {
        return RECT{LRound(L.ox + x * s), LRound(L.oy + y * s), LRound(L.ox + (x + w) * s), LRound(L.oy + (y + h) * s)};
    };

    L.rcHelp = R(320.0f, 21.0f, 28.0f, 28.0f);
    L.rcClose = R(354.0f, 21.0f, 28.0f, 28.0f);
    L.rcBadge = R(318.0f, 63.0f, 64.0f, 24.0f);
    L.rcSliderTrack = R(26.0f, 110.0f, 352.0f, 6.0f);
    L.rcSliderHit = R(12.0f, 90.0f, 380.0f, 46.0f);

    const float styleGap = 6.0f;
    const float styleW = (360.0f - styleGap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        L.rcStyle[i] = R(22.0f + static_cast<float>(i) * (styleW + styleGap), 178.0f, styleW, 38.0f);
    }

    L.rcDodge = R(22.0f, 232.0f, 360.0f, 46.0f);
    L.rcDodgeSwitch = R(326.0f, 243.0f, 42.0f, 24.0f);
    L.rcPeek = R(22.0f, 284.0f, 360.0f, 46.0f);
    L.rcPeekSwitch = R(326.0f, 295.0f, 42.0f, 24.0f);
    L.rcPeekBadge = R(326.0f, 338.0f, 56.0f, 24.0f);
    L.rcPeekRadiusTrack = R(26.0f, 374.0f, 352.0f, 6.0f);
    L.rcPeekRadiusHit = R(12.0f, 352.0f, 380.0f, 46.0f);
    L.rcLock = R(22.0f, 412.0f, 232.0f, 42.0f);
    L.rcNewPane = R(262.0f, 412.0f, 120.0f, 42.0f);
    L.rcRemove = R(22.0f, 462.0f, 176.0f, 36.0f);
    L.rcVisibleToggle = R(206.0f, 462.0f, 176.0f, 36.0f);
    L.rcStartupRow = R(14.0f, 522.0f, 252.0f, 40.0f);
    L.rcStartupBox = R(22.0f, 534.0f, 16.0f, 16.0f);
    L.rcExit = R(330.0f, 528.0f, 52.0f, 28.0f);
    L.rcExitHit = R(318.0f, 521.0f, 72.0f, 40.0f);
    return L;
}

int ControlPanel::HitTest(int x, int y, const Layout& layout) const {
    auto in = [x, y](const RECT& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
    if (in(layout.rcHelp)) return kHitHelp;
    if (in(layout.rcClose)) return kHitClose;
    if (in(layout.rcSliderHit)) return kHitSlider;
    for (int i = 0; i < 4; ++i) {
        if (in(layout.rcStyle[i])) return kHitStyle0 + i;
    }
    if (in(layout.rcDodge)) return kHitDodge;
    if (in(layout.rcPeek)) return kHitPeek;
    if (in(layout.rcPeekRadiusHit)) return kHitPeekRadius;
    if (in(layout.rcLock)) return kHitLock;
    if (in(layout.rcNewPane)) return kHitNewPane;
    if (in(layout.rcRemove)) return state_.canRemovePane ? kHitRemovePane : kHitNone;
    if (in(layout.rcVisibleToggle)) return kHitVisible;
    if (in(layout.rcStartupRow)) return kHitStartup;
    if (in(layout.rcExitHit)) return kHitExit;
    return kHitNone;
}

bool ControlPanel::IsHitInteractive(int hit) const {
    if (hit == kHitNone) return false;
    if (hit == kHitRemovePane) return state_.canRemovePane;
    return true;
}

void ControlPanel::UpdateCursor() {
    if (!hwnd_) return;
    const Layout layout = ComputeLayout(dpi_);
    int hit = kHitNone;
    if (lastMouse_.x >= 0 && lastMouse_.y >= 0) {
        hit = HitTest(lastMouse_.x, lastMouse_.y, layout);
    }
    const bool hand = sliderDragging_ || IsHitInteractive(hit);
    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
}

void ControlPanel::UpdateHover(int x, int y) {
    lastMouse_ = POINT{x, y};
    if (sliderDragging_) {
        UpdateCursor();
        return;
    }
    const Layout layout = ComputeLayout(dpi_);
    const int hit = HitTest(x, y, layout);
    if (hit != hoverId_) {
        hoverId_ = hit;
        Render();
    }
    UpdateCursor();
}

void ControlPanel::UpdateSliderFromPoint(int hit, int x, bool commit) {
    const Layout layout = ComputeLayout(dpi_);
    const bool radius = hit == kHitPeekRadius;
    const RECT& track = radius ? layout.rcPeekRadiusTrack : layout.rcSliderTrack;
    const int lo = radius ? kMinPeekRadiusDip : kMinBlurDip;
    const int hi = radius ? kMaxPeekRadiusDip : kMaxBlurDip;

    const float left = static_cast<float>(track.left);
    const float width = std::max(1.0f, static_cast<float>(track.right - track.left));
    const float t = std::clamp((static_cast<float>(x) - left) / width, 0.0f, 1.0f);
    const int value = std::clamp(lo + LRound(t * static_cast<float>(hi - lo)), lo, hi);
    const int current = radius ? state_.peekRadius : state_.blur;
    if (value == current && !commit) {
        return;
    }
    if (radius) {
        state_.peekRadius = value;
        if (app_) {
            app_->OnControlsPeekRadiusChanged(value, commit);
        }
    } else {
        state_.blur = value;
        if (app_) {
            app_->OnControlsBlurChanged(value, commit);
        }
    }
}

void ControlPanel::CommitActiveSlider() {
    if (!app_) return;
    if (activeSlider_ == kHitPeekRadius) {
        app_->OnControlsPeekRadiusChanged(state_.peekRadius, true);
    } else {
        app_->OnControlsBlurChanged(state_.blur, true);
    }
}

void ControlPanel::Invoke(int hit) {
    App* app = app_;
    if (!app) return;
    switch (hit) {
        case kHitHelp:
            app->OnControlsAbout();
            break;
        case kHitClose:
            Hide(true);
            break;
        case kHitStyle0:
        case kHitStyle1:
        case kHitStyle2:
        case kHitStyle3:
            app->OnControlsStyleChanged(hit - kHitStyle0);
            break;
        case kHitDodge:
            app->OnControlsToggleDodge();
            break;
        case kHitPeek:
            app->OnControlsTogglePeek();
            break;
        case kHitLock:
            app->OnControlsToggleLock();
            break;
        case kHitNewPane:
            app->OnControlsNewPane();
            break;
        case kHitRemovePane:
            app->OnControlsRemovePane();
            break;
        case kHitVisible:
            app->OnControlsToggleVisible();
            break;
        case kHitStartup:
            app->OnControlsToggleStartup();
            break;
        case kHitExit:
            app->OnControlsExit();
            break;
        default:
            break;
    }
}

void ControlPanel::Hide(bool notifyApp) {
    if (!hwnd_) return;
    const bool wasVisible = visible_;
    visible_ = false;
    sliderDragging_ = false;
    pressedId_ = kHitNone;
    hoverId_ = kHitNone;
    trackingMouse_ = false;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    if (IsWindowVisible(hwnd_)) {
        suppressDeactivate_ = true;
        ShowWindow(hwnd_, SW_HIDE);
        suppressDeactivate_ = false;
    }
    if (wasVisible && notifyApp && app_) {
        app_->OnControlsHidden();
    }
}

void ControlPanel::Sync(const ControlsState& state) {
    state_ = state;
    if (hwnd_ && visible_) {
        Render();
    }
}

void ControlPanel::BringToTop() {
    if (!hwnd_ || !visible_) {
        return;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
}

void ControlPanel::ShowAt(int x, int y, int dpi) {
    if (!hwnd_) return;
    dpi_ = std::max(48, dpi);
    const SIZE size = WindowSizeForDpi(dpi_);
    visible_ = true;
    suppressDeactivate_ = true;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, size.cx, size.cy, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    ForceForeground(hwnd_);
    suppressDeactivate_ = false;
    hoverId_ = kHitNone;
    pressedId_ = kHitNone;
    sliderDragging_ = false;
    activeSlider_ = kHitSlider;
    trackingMouse_ = false;
    lastMouse_ = POINT{-1, -1};
    Render();
    Log("controls: shown at %d,%d %dx%d dpi=%d", x, y, static_cast<int>(size.cx), static_cast<int>(size.cy), dpi_);
}

void ControlPanel::ShowAnchoredToButton(const RECT& buttonRect, int dpi) {
    const float s = DpiScale(std::max(48, dpi));
    const float shadow = kShadowDip * s;
    const float cw = kContentWidthDip * s;
    const float ch = kContentHeightDip * s;
    const int margin = LRound(8.0f * s);

    HMONITOR monitor = MonitorFromRect(&buttonRect, MONITOR_DEFAULTTONEAREST);
    const RECT work = WorkAreaForMonitor(monitor);

    int contentRight = buttonRect.right;
    int contentLeft = contentRight - LRound(cw);
    const int minLeft = work.left + margin;
    const int maxLeft = std::max(minLeft, static_cast<int>(work.right) - margin - LRound(cw));
    contentLeft = std::clamp(contentLeft, minLeft, maxLeft);

    int contentTop = buttonRect.bottom + LRound(8.0f * s);
    if (contentTop + LRound(ch) > work.bottom - margin) {
        contentTop = buttonRect.top - LRound(8.0f * s) - LRound(ch);
    }
    const int minTop = work.top + margin;
    const int maxTop = std::max(minTop, static_cast<int>(work.bottom) - margin - LRound(ch));
    contentTop = std::clamp(contentTop, minTop, maxTop);

    const int x = contentLeft - LRound(shadow);
    const int y = contentTop - LRound(shadow);
    ShowAt(x, y, dpi);
}

void ControlPanel::ShowAnchoredToCursor(POINT cursor, int dpi) {
    const float s = DpiScale(std::max(48, dpi));
    const float shadow = kShadowDip * s;
    const int cw = LRound(kContentWidthDip * s);
    const int ch = LRound(kContentHeightDip * s);
    const int margin = LRound(10.0f * s);
    const int gap = LRound(12.0f * s);

    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    const RECT work = WorkAreaForMonitor(monitor);

    int contentLeft = cursor.x + gap;
    if (contentLeft + cw > work.right - margin) {
        contentLeft = cursor.x - cw - gap;
    }
    int contentTop = cursor.y + gap;
    if (contentTop + ch > work.bottom - margin) {
        contentTop = cursor.y - ch - gap;
    }
    const int minLeft = work.left + margin;
    const int maxLeft = std::max(minLeft, static_cast<int>(work.right) - margin - cw);
    const int minTop = work.top + margin;
    const int maxTop = std::max(minTop, static_cast<int>(work.bottom) - margin - ch);
    contentLeft = std::clamp(contentLeft, minLeft, maxLeft);
    contentTop = std::clamp(contentTop, minTop, maxTop);

    ShowAt(contentLeft - LRound(shadow), contentTop - LRound(shadow), dpi);
}

void ControlPanel::Render() {
    if (!hwnd_ || !visible_) {
        return;
    }
    EnsureGdiplus();

    const Layout L = ComputeLayout(dpi_);
    const int w = L.winW;
    const int h = L.winH;
    if (w <= 0 || h <= 0) {
        return;
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        return;
    }
    HDC memDc = CreateCompatibleDC(nullptr);
    HGDIOBJ oldBitmap = SelectObject(memDc, dib);

    {
        Bitmap bitmap(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));

        const float s = L.scale;
        const float ox = L.ox;
        const float oy = L.oy;
        const float cw = kContentWidthDip * s;
        const float ch = kContentHeightDip * s;

        auto R = [&](float x, float y, float ww, float hh) -> RectF {
            return RF(ox + x * s, oy + y * s, ww * s, hh * s);
        };

        // Soft drop shadow.
        for (int i = 10; i >= 1; --i) {
            const float grow = static_cast<float>(i) * 1.25f * s;
            const float offsetY = 5.0f * s + static_cast<float>(i) * 0.22f * s;
            const int alpha = 5 + i;
            FillRound(g, ox - grow, oy - grow + offsetY, cw + grow * 2.0f, ch + grow * 2.0f, (kPanelRadiusDip + static_cast<float>(i) * 1.1f) * s,
                      C(0, 0, 0, alpha));
        }

        // Panel body.
        FillRoundGradient(g, ox, oy, cw, ch, kPanelRadiusDip * s, C(28, 36, 51, 250), C(16, 21, 32, 250));
        StrokeRound(g, ox + 0.5f, oy + 0.5f, cw - 1.0f, ch - 1.0f, kPanelRadiusDip * s, C(255, 255, 255, 36), std::max(1.0f, 1.0f * s));

        // Header.
        DrawGlassMark(g, ox + 22.0f * s, oy + 20.0f * s, 32.0f * s, s);
        FontFamily family(L"Segoe UI");
        FontFamily semiFamily(L"Segoe UI Semibold");
        const bool hasSemi = semiFamily.IsAvailable();
        auto familyFor = [&](bool semi) -> FontFamily* { return (semi && hasSemi) ? &semiFamily : &family; };
        auto styleFor = [&](bool semi) -> INT {
            if (semi) return hasSemi ? FontStyleRegular : FontStyleBold;
            return FontStyleRegular;
        };

        Font titleFont(familyFor(true), 18.5f * s, styleFor(true), UnitPixel);
        Font subFont(&family, 11.2f * s, FontStyleRegular, UnitPixel);
        Font sectionFont(familyFor(true), 10.4f * s, styleFor(true), UnitPixel);
        Font labelFont(familyFor(true), 12.6f * s, styleFor(true), UnitPixel);
        Font bodyFont(&family, 12.2f * s, FontStyleRegular, UnitPixel);
        Font bodySemiFont(familyFor(true), 12.2f * s, styleFor(true), UnitPixel);
        Font buttonFont(familyFor(true), 12.6f * s, styleFor(true), UnitPixel);
        Font buttonSmallFont(familyFor(true), 12.0f * s, styleFor(true), UnitPixel);
        Font badgeFont(familyFor(true), 11.2f * s, styleFor(true), UnitPixel);
        Font smallFont(&family, 10.2f * s, FontStyleRegular, UnitPixel);
        Font helpFont(familyFor(true), 13.0f * s, styleFor(true), UnitPixel);
        Font exitFont(familyFor(true), 12.2f * s, styleFor(true), UnitPixel);

        DrawTextIn(g, L"ScreenBlur", titleFont, ox + 62.0f * s, oy + 15.0f * s, 250.0f * s, 26.0f * s, C(245, 248, 255),
                   StringAlignmentNear);
        DrawTextIn(g, L"Frosted glass controls", subFont, ox + 62.0f * s, oy + 40.0f * s, 250.0f * s, 16.0f * s, C(148, 163, 184),
                   StringAlignmentNear);

        // Header buttons: help and close.
        auto drawRoundIconButton = [&](const RECT& rc, bool hot, bool pressed) {
            const float x = static_cast<float>(rc.left);
            const float y = static_cast<float>(rc.top);
            const float ww = static_cast<float>(rc.right - rc.left);
            const float hh = static_cast<float>(rc.bottom - rc.top);
            if (hot || pressed) {
                FillRound(g, x, y, ww, hh, ww * 0.5f, C(255, 255, 255, pressed ? 38 : 26));
            }
        };
        const bool helpHot = hoverId_ == kHitHelp;
        drawRoundIconButton(L.rcHelp, helpHot, pressedId_ == kHitHelp);
        DrawTextIn(g, L"?", helpFont, static_cast<float>(L.rcHelp.left), static_cast<float>(L.rcHelp.top) - 0.5f * s,
                   static_cast<float>(L.rcHelp.right - L.rcHelp.left), static_cast<float>(L.rcHelp.bottom - L.rcHelp.top),
                   helpHot ? C(255, 255, 255) : C(192, 204, 222), StringAlignmentCenter);

        const bool closeHot = hoverId_ == kHitClose;
        drawRoundIconButton(L.rcClose, closeHot, pressedId_ == kHitClose);
        {
            const float cx = (L.rcClose.left + L.rcClose.right) * 0.5f;
            const float cy = (L.rcClose.top + L.rcClose.bottom) * 0.5f;
            const float arm = 4.6f * s;
            Pen xPen(closeHot ? C(255, 255, 255) : C(190, 202, 220), std::max(1.3f, 1.65f * s));
            xPen.SetStartCap(LineCapRound);
            xPen.SetEndCap(LineCapRound);
            g.DrawLine(&xPen, cx - arm, cy - arm, cx + arm, cy + arm);
            g.DrawLine(&xPen, cx - arm, cy + arm, cx + arm, cy - arm);
        }

        // Blur section label and value badge.
        DrawTextIn(g, L"BLUR STRENGTH", sectionFont, ox + 22.0f * s, oy + 68.0f * s, 220.0f * s, 16.0f * s, C(148, 166, 192),
                   StringAlignmentNear);
        {
            const float bx = static_cast<float>(L.rcBadge.left);
            const float by = static_cast<float>(L.rcBadge.top);
            const float bw = static_cast<float>(L.rcBadge.right - L.rcBadge.left);
            const float bh = static_cast<float>(L.rcBadge.bottom - L.rcBadge.top);
            FillRound(g, bx, by, bw, bh, bh * 0.5f, C(255, 255, 255, 20));
            StrokeRound(g, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, bh * 0.5f, C(255, 255, 255, 30), std::max(1.0f, 1.0f * s));
            const std::wstring badgeText = state_.blur <= 0 ? L"Off" : Format(L"%d px", state_.blur);
            DrawTextIn(g, badgeText, badgeFont, bx, by - 0.5f * s, bw, bh, C(232, 242, 255), StringAlignmentCenter);
        }

        // Slider.
        const RECT& track = L.rcSliderTrack;
        const float tx = static_cast<float>(track.left);
        const float ty = static_cast<float>(track.top);
        const float tw = static_cast<float>(track.right - track.left);
        const float th = static_cast<float>(track.bottom - track.top);
        const float t = static_cast<float>(std::clamp(state_.blur, kMinBlurDip, kMaxBlurDip) - kMinBlurDip) /
                        static_cast<float>(kMaxBlurDip - kMinBlurDip);
        const float thumbX = tx + t * tw;
        const float cy = ty + th * 0.5f;
        const bool sliderHot = hoverId_ == kHitSlider || sliderDragging_ || pressedId_ == kHitSlider;

        FillRound(g, tx, ty, tw, th, th * 0.5f, C(255, 255, 255, 36));
        const float fillW = std::max(0.0f, thumbX - tx);
        if (fillW > 0.01f) {
            FillRoundGradient(g, tx, ty, fillW, th, std::min(fillW, th) * 0.5f, C(112, 207, 255), C(62, 137, 247));
        }
        // Reference ticks for the four classic presets.
        for (int i = 0; i < kBlurPresetCount; ++i) {
            const float p = static_cast<float>(kBlurPresets[i].dip - kMinBlurDip) / static_cast<float>(kMaxBlurDip - kMinBlurDip);
            const float px = tx + tw * p;
            SolidBrush tickBrush(C(255, 255, 255, 105));
            g.FillEllipse(&tickBrush, px - 1.25f * s, cy - 1.25f * s, 2.5f * s, 2.5f * s);
        }
        if (sliderHot) {
            SolidBrush glow(C(92, 158, 255, 62));
            g.FillEllipse(&glow, thumbX - 15.0f * s, cy - 15.0f * s, 30.0f * s, 30.0f * s);
        }
        {
            SolidBrush shadow(C(0, 0, 0, 80));
            g.FillEllipse(&shadow, thumbX - 9.5f * s, cy - 7.5f * s, 19.0f * s, 19.0f * s);
            SolidBrush thumb(C(255, 255, 255));
            g.FillEllipse(&thumb, thumbX - 8.5f * s, cy - 8.5f * s, 17.0f * s, 17.0f * s);
            Pen ring(C(99, 178, 255), std::max(1.6f, 2.2f * s));
            g.DrawEllipse(&ring, thumbX - 8.5f * s, cy - 8.5f * s, 17.0f * s, 17.0f * s);
            SolidBrush dot(C(255, 95, 174, 255));
            g.FillEllipse(&dot, thumbX - 2.5f * s, cy - 2.5f * s, 5.0f * s, 5.0f * s);
        }
        // Tick labels.
        const std::wstring tickLabels[5] = {L"0", L"Light", L"Medium", L"Strong", L"Heavy"};
        const int tickValues[5] = {0, 12, 24, 40, 64};
        for (int i = 0; i < 5; ++i) {
            const float p = static_cast<float>(tickValues[i] - kMinBlurDip) / static_cast<float>(kMaxBlurDip - kMinBlurDip);
            const float px = tx + tw * p;
            const bool exact = state_.blur == tickValues[i];
            const Color color = exact ? C(164, 204, 255) : C(134, 150, 173);
            if (i == 0) {
                DrawTextIn(g, tickLabels[i], smallFont, px - 2.0f * s, oy + 126.0f * s, 40.0f * s, 15.0f * s, color, StringAlignmentNear);
            } else if (i == 4) {
                DrawTextIn(g, tickLabels[i], smallFont, px - 60.0f * s, oy + 126.0f * s, 60.0f * s, 15.0f * s, color,
                           StringAlignmentFar);
            } else {
                DrawTextIn(g, tickLabels[i], smallFont, px - 36.0f * s, oy + 126.0f * s, 72.0f * s, 15.0f * s, color,
                           StringAlignmentCenter);
            }
        }

        // Glass style section.
        DrawTextIn(g, L"GLASS STYLE", sectionFont, ox + 22.0f * s, oy + 154.0f * s, 220.0f * s, 16.0f * s, C(148, 166, 192),
                   StringAlignmentNear);
        const std::wstring styleNames[4] = {L"Clear", L"Frost", L"Smoke", L"Midnight"};
        const Color styleDots[4] = {C(178, 198, 222), C(241, 247, 255), C(104, 119, 146), C(70, 106, 190)};
        for (int i = 0; i < 4; ++i) {
            const RECT& rc = L.rcStyle[i];
            const float x = static_cast<float>(rc.left);
            const float y = static_cast<float>(rc.top);
            const float ww = static_cast<float>(rc.right - rc.left);
            const float hh = static_cast<float>(rc.bottom - rc.top);
            const bool selected = static_cast<int>(state_.style) == i;
            const bool hot = hoverId_ == kHitStyle0 + i;
            const bool pressed = pressedId_ == kHitStyle0 + i;
            if (selected) {
                FillRoundGradient(g, x, y, ww, hh, 11.0f * s, hot ? C(76, 154, 250) : C(58, 139, 240),
                                  hot ? C(49, 124, 233) : C(43, 115, 228));
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, 11.0f * s, C(170, 214, 255, 185), std::max(1.0f, 1.0f * s));
            } else {
                FillRound(g, x, y, ww, hh, 11.0f * s, C(255, 255, 255, pressed ? 44 : (hot ? 34 : 18)));
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, 11.0f * s, C(255, 255, 255, hot ? 52 : 28),
                            std::max(1.0f, 1.0f * s));
            }
            const float dotX = x + 14.0f * s;
            const float midY = y + hh * 0.5f;
            SolidBrush dot(styleDots[i]);
            g.FillEllipse(&dot, dotX - 3.5f * s, midY - 3.5f * s, 7.0f * s, 7.0f * s);
            Pen dotRing(C(255, 255, 255, selected ? 185 : 110), std::max(1.0f, 1.0f * s));
            g.DrawEllipse(&dotRing, dotX - 3.5f * s, midY - 3.5f * s, 7.0f * s, 7.0f * s);
            DrawTextIn(g, styleNames[i], buttonSmallFont, x + 23.0f * s, y - 0.5f * s, ww - 25.0f * s, hh,
                       selected ? C(255, 255, 255) : (hot ? C(246, 250, 255) : C(211, 222, 238)), StringAlignmentNear);
        }

        // Pointer modes: Dodge mouse and Peek mode (mutually exclusive).
        auto drawToggleRow = [&](const RECT& rcRow, const RECT& rcSwitch, const std::wstring& title, const std::wstring& subtitle,
                                 bool on, bool hot, bool pressed) {
            const float x = static_cast<float>(rcRow.left);
            const float y = static_cast<float>(rcRow.top);
            const float ww = static_cast<float>(rcRow.right - rcRow.left);
            const float hh = static_cast<float>(rcRow.bottom - rcRow.top);
            if (on) {
                FillRoundGradient(g, x, y, ww, hh, 12.0f * s, C(52, 122, 226, pressed ? 66 : (hot ? 58 : 44)),
                                  C(36, 94, 192, pressed ? 66 : (hot ? 58 : 44)));
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, 12.0f * s, C(124, 190, 255, hot ? 175 : 130),
                            std::max(1.0f, 1.1f * s));
            } else {
                FillRound(g, x, y, ww, hh, 12.0f * s, C(255, 255, 255, pressed ? 26 : (hot ? 18 : 10)));
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, 12.0f * s, C(255, 255, 255, hot ? 40 : 24),
                            std::max(1.0f, 1.0f * s));
            }
            // Avoid "&&" here: this is GDI+, not Win32 menu text, so the title is literal.
            DrawTextIn(g, title, bodySemiFont, x + 14.0f * s, y + 5.0f * s, ww - 92.0f * s, 20.0f * s,
                       (on || hot) ? C(255, 255, 255) : C(226, 235, 248), StringAlignmentNear);
            DrawTextIn(g, subtitle, smallFont, x + 14.0f * s, y + 23.0f * s, ww - 92.0f * s, 15.0f * s,
                       on ? C(196, 217, 245) : C(140, 156, 180), StringAlignmentNear);

            const float sx = static_cast<float>(rcSwitch.left);
            const float sy = static_cast<float>(rcSwitch.top);
            const float sww = static_cast<float>(rcSwitch.right - rcSwitch.left);
            const float swh = static_cast<float>(rcSwitch.bottom - rcSwitch.top);
            if (on) {
                FillRoundGradient(g, sx, sy, sww, swh, swh * 0.5f, C(106, 180, 255), C(52, 130, 244));
                StrokeRound(g, sx + 0.5f, sy + 0.5f, sww - 1.0f, swh - 1.0f, swh * 0.5f, C(188, 226, 255, 190),
                            std::max(1.0f, 1.0f * s));
            } else {
                FillRound(g, sx, sy, sww, swh, swh * 0.5f, C(255, 255, 255, 30));
                StrokeRound(g, sx + 0.5f, sy + 0.5f, sww - 1.0f, swh - 1.0f, swh * 0.5f, C(255, 255, 255, 60),
                            std::max(1.0f, 1.0f * s));
            }
            const float knobR = swh * 0.5f - 3.0f * s;
            const float knobX = on ? (sx + sww - 3.0f * s - knobR) : (sx + 3.0f * s + knobR);
            const float knobY = sy + swh * 0.5f;
            SolidBrush knobShadow(C(0, 0, 0, 70));
            g.FillEllipse(&knobShadow, knobX - knobR - 0.5f * s, knobY - knobR + 1.0f * s, (knobR + 0.5f * s) * 2.0f,
                          (knobR + 0.5f * s) * 2.0f);
            SolidBrush knob(C(248, 251, 255));
            g.FillEllipse(&knob, knobX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f);
        };

        drawToggleRow(L.rcDodge, L.rcDodgeSwitch, L"Dodge mouse", L"Bottom edge retreats from your cursor", state_.dodge,
                      hoverId_ == kHitDodge, pressedId_ == kHitDodge);
        drawToggleRow(L.rcPeek, L.rcPeekSwitch, L"Peek mode", L"Unblur a circle around your cursor", state_.peek,
                      hoverId_ == kHitPeek, pressedId_ == kHitPeek);

        // Peek radius slider (dimmed while peek mode is off, but still adjustable).
        {
            const bool peekOn = state_.peek;
            DrawTextIn(g, L"PEEK RADIUS", sectionFont, ox + 22.0f * s, oy + 341.0f * s, 220.0f * s, 16.0f * s,
                       peekOn ? C(170, 196, 232) : C(132, 148, 172), StringAlignmentNear);
            {
                const float bx = static_cast<float>(L.rcPeekBadge.left);
                const float by = static_cast<float>(L.rcPeekBadge.top);
                const float bw = static_cast<float>(L.rcPeekBadge.right - L.rcPeekBadge.left);
                const float bh = static_cast<float>(L.rcPeekBadge.bottom - L.rcPeekBadge.top);
                FillRound(g, bx, by, bw, bh, bh * 0.5f, C(255, 255, 255, peekOn ? 20 : 12));
                StrokeRound(g, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, bh * 0.5f, C(255, 255, 255, peekOn ? 30 : 20),
                            std::max(1.0f, 1.0f * s));
                const std::wstring text = Format(L"%d px", state_.peekRadius);
                DrawTextIn(g, text, badgeFont, bx, by - 0.5f * s, bw, bh,
                           peekOn ? C(232, 242, 255) : C(176, 190, 212), StringAlignmentCenter);
            }

            const RECT& pTrack = L.rcPeekRadiusTrack;
            const float pTx = static_cast<float>(pTrack.left);
            const float pTy = static_cast<float>(pTrack.top);
            const float pTw = static_cast<float>(pTrack.right - pTrack.left);
            const float pTh = static_cast<float>(pTrack.bottom - pTrack.top);
            const int radius = std::clamp(state_.peekRadius, kMinPeekRadiusDip, kMaxPeekRadiusDip);
            const float pFrac = static_cast<float>(radius - kMinPeekRadiusDip) /
                                static_cast<float>(kMaxPeekRadiusDip - kMinPeekRadiusDip);
            const float pThumbX = pTx + pFrac * pTw;
            const float pCy = pTy + pTh * 0.5f;
            const bool radiusHot = hoverId_ == kHitPeekRadius ||
                                   (sliderDragging_ && activeSlider_ == kHitPeekRadius) || pressedId_ == kHitPeekRadius;
            const int strongAlpha = peekOn ? 255 : 145;

            FillRound(g, pTx, pTy, pTw, pTh, pTh * 0.5f, C(255, 255, 255, peekOn ? 36 : 24));
            const float pFillW = std::max(0.0f, pThumbX - pTx);
            if (pFillW > 0.01f) {
                FillRoundGradient(g, pTx, pTy, pFillW, pTh, std::min(pFillW, pTh) * 0.5f, C(112, 207, 255, strongAlpha),
                                  C(62, 137, 247, strongAlpha));
            }
            if (radiusHot) {
                SolidBrush glow(C(92, 158, 255, peekOn ? 62 : 28));
                g.FillEllipse(&glow, pThumbX - 14.0f * s, pCy - 14.0f * s, 28.0f * s, 28.0f * s);
            }
            {
                const float thumbR = 7.6f * s;
                SolidBrush shadow(C(0, 0, 0, 70));
                g.FillEllipse(&shadow, pThumbX - thumbR - 0.8f * s, pCy - thumbR + 1.0f * s, (thumbR + 0.8f * s) * 2.0f,
                              (thumbR + 0.8f * s) * 2.0f);
                SolidBrush thumb(C(248, 251, 255, strongAlpha));
                g.FillEllipse(&thumb, pThumbX - thumbR, pCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
                Pen ring(C(99, 178, 255, strongAlpha), std::max(1.5f, 2.0f * s));
                g.DrawEllipse(&ring, pThumbX - thumbR, pCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
                SolidBrush dot(C(255, 95, 174, strongAlpha));
                g.FillEllipse(&dot, pThumbX - 2.2f * s, pCy - 2.2f * s, 4.4f * s, 4.4f * s);
            }
            DrawTextIn(g, L"24 px", smallFont, pTx, oy + 385.0f * s, 60.0f * s, 15.0f * s,
                       C(134, 150, 173, peekOn ? 255 : 190), StringAlignmentNear);
            DrawTextIn(g, L"320 px", smallFont, pTx + pTw - 80.0f * s, oy + 385.0f * s, 80.0f * s, 15.0f * s,
                       C(134, 150, 173, peekOn ? 255 : 190), StringAlignmentFar);
        }

        // Primary actions.
        auto drawButton = [&](const RECT& rc, bool primary, bool enabled, bool hot, bool pressed) {
            const float x = static_cast<float>(rc.left);
            const float y = static_cast<float>(rc.top);
            const float ww = static_cast<float>(rc.right - rc.left);
            const float hh = static_cast<float>(rc.bottom - rc.top);
            const float radius = 12.0f * s;
            if (primary) {
                const Color top = pressed ? C(49, 117, 219) : (hot ? C(90, 163, 255) : C(74, 149, 247));
                const Color bottom = pressed ? C(39, 102, 204) : (hot ? C(58, 137, 245) : C(47, 123, 230));
                FillRoundGradient(g, x, y, ww, hh, radius, top, bottom);
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, radius, C(255, 255, 255, 70), std::max(1.0f, 1.0f * s));
            } else {
                const int alpha = !enabled ? 8 : (pressed ? 50 : (hot ? 36 : 20));
                FillRound(g, x, y, ww, hh, radius, C(255, 255, 255, alpha));
                StrokeRound(g, x + 0.5f, y + 0.5f, ww - 1.0f, hh - 1.0f, radius, C(255, 255, 255, enabled ? (hot ? 44 : 26) : 12),
                            std::max(1.0f, 1.0f * s));
            }
        };

        {
            const bool hot = hoverId_ == kHitLock;
            drawButton(L.rcLock, true, true, hot, pressedId_ == kHitLock);
            const std::wstring text = state_.interactive ? L"Lock panes (click-through)" : L"Unlock panes";
            DrawTextIn(g, text, buttonFont, static_cast<float>(L.rcLock.left), static_cast<float>(L.rcLock.top) - 0.5f * s,
                       static_cast<float>(L.rcLock.right - L.rcLock.left), static_cast<float>(L.rcLock.bottom - L.rcLock.top),
                       C(255, 255, 255), StringAlignmentCenter);
        }
        {
            const bool hot = hoverId_ == kHitNewPane;
            drawButton(L.rcNewPane, false, true, hot, pressedId_ == kHitNewPane);
            DrawTextIn(g, L"+ New pane", buttonFont, static_cast<float>(L.rcNewPane.left),
                       static_cast<float>(L.rcNewPane.top) - 0.5f * s, static_cast<float>(L.rcNewPane.right - L.rcNewPane.left),
                       static_cast<float>(L.rcNewPane.bottom - L.rcNewPane.top), hot ? C(255, 255, 255) : C(226, 235, 248),
                       StringAlignmentCenter);
        }
        {
            const bool enabled = state_.canRemovePane;
            const bool hot = enabled && hoverId_ == kHitRemovePane;
            drawButton(L.rcRemove, false, enabled, hot, enabled && pressedId_ == kHitRemovePane);
            const Color textColor = !enabled ? C(140, 158, 184, 140) : (hot ? C(255, 255, 255) : C(215, 225, 240));
            DrawTextIn(g, L"Remove pane", bodySemiFont, static_cast<float>(L.rcRemove.left),
                       static_cast<float>(L.rcRemove.top) - 0.5f * s, static_cast<float>(L.rcRemove.right - L.rcRemove.left),
                       static_cast<float>(L.rcRemove.bottom - L.rcRemove.top), textColor, StringAlignmentCenter);
        }
        {
            const bool hot = hoverId_ == kHitVisible;
            drawButton(L.rcVisibleToggle, false, true, hot, pressedId_ == kHitVisible);
            const std::wstring text = state_.panesVisible ? L"Hide panes" : L"Show panes";
            DrawTextIn(g, text, bodySemiFont, static_cast<float>(L.rcVisibleToggle.left),
                       static_cast<float>(L.rcVisibleToggle.top) - 0.5f * s,
                       static_cast<float>(L.rcVisibleToggle.right - L.rcVisibleToggle.left),
                       static_cast<float>(L.rcVisibleToggle.bottom - L.rcVisibleToggle.top),
                       hot ? C(255, 255, 255) : C(215, 225, 240), StringAlignmentCenter);
        }

        // Separator.
        {
            Pen sep(C(255, 255, 255, 24), std::max(1.0f, 1.0f * s));
            g.DrawLine(&sep, ox + 22.0f * s, oy + 512.0f * s, ox + 382.0f * s, oy + 512.0f * s);
        }

        // Footer: Start with Windows checkbox.
        {
            const bool hot = hoverId_ == kHitStartup;
            if (hot || pressedId_ == kHitStartup) {
                FillRound(g, static_cast<float>(L.rcStartupRow.left), static_cast<float>(L.rcStartupRow.top),
                          static_cast<float>(L.rcStartupRow.right - L.rcStartupRow.left),
                          static_cast<float>(L.rcStartupRow.bottom - L.rcStartupRow.top), 8.0f * s, C(255, 255, 255, 14));
            }
            const float bx = static_cast<float>(L.rcStartupBox.left);
            const float by = static_cast<float>(L.rcStartupBox.top);
            const float bs = static_cast<float>(L.rcStartupBox.right - L.rcStartupBox.left);
            if (state_.startWithWindows) {
                FillRoundGradient(g, bx, by, bs, bs, 4.5f * s, C(96, 168, 255), C(50, 126, 240));
                StrokeRound(g, bx + 0.5f, by + 0.5f, bs - 1.0f, bs - 1.0f, 4.5f * s, C(180, 220, 255, 200), std::max(1.0f, 1.2f * s));
                Pen check(C(255, 255, 255), std::max(1.6f, 2.0f * s));
                check.SetStartCap(LineCapRound);
                check.SetEndCap(LineCapRound);
                check.SetLineJoin(LineJoinRound);
                const PointF pts[3] = {PointF(bx + 3.8f * s, by + bs * 0.52f), PointF(bx + bs * 0.43f, by + bs * 0.76f),
                                       PointF(bx + bs * 0.81f, by + bs * 0.24f)};
                g.DrawLines(&check, pts, 3);
            } else {
                FillRound(g, bx, by, bs, bs, 4.5f * s, C(255, 255, 255, hot ? 24 : 14));
                StrokeRound(g, bx + 0.5f, by + 0.5f, bs - 1.0f, bs - 1.0f, 4.5f * s, C(255, 255, 255, hot ? 110 : 80),
                            std::max(1.0f, 1.3f * s));
            }
            DrawTextIn(g, L"Start with Windows", bodyFont, bx + bs + 9.0f * s, static_cast<float>(L.rcStartupRow.top),
                       static_cast<float>(L.rcStartupRow.right) - (bx + bs + 9.0f * s), static_cast<float>(L.rcStartupRow.bottom - L.rcStartupRow.top),
                       hot ? C(255, 255, 255) : C(213, 223, 238), StringAlignmentNear);
        }

        // Footer: Exit.
        {
            const bool hot = hoverId_ == kHitExit;
            const bool pressed = pressedId_ == kHitExit;
            if (hot || pressed) {
                FillRound(g, static_cast<float>(L.rcExitHit.left), static_cast<float>(L.rcExitHit.top),
                          static_cast<float>(L.rcExitHit.right - L.rcExitHit.left),
                          static_cast<float>(L.rcExitHit.bottom - L.rcExitHit.top), 9.0f * s, C(255, 96, 96, pressed ? 58 : 34));
            }
            DrawTextIn(g, L"Exit", exitFont, static_cast<float>(L.rcExit.left), static_cast<float>(L.rcExit.top) - 0.5f * s,
                       static_cast<float>(L.rcExit.right - L.rcExit.left), static_cast<float>(L.rcExit.bottom - L.rcExit.top),
                       hot ? C(255, 220, 220) : C(255, 154, 154), StringAlignmentCenter);
        }
    }

    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    POINT dst{wr.left, wr.top};
    SIZE size{w, h};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screen, &dst, &size, memDc, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);

    if (!snapshotDir_.empty() && snapshotCount_ < 120) {
        SaveLayerPreview(snapshotDir_, L"controls", bits, w, h, w * 4, snapshotCount_++);
    }

    SelectObject(memDc, oldBitmap);
    DeleteDC(memDc);
    DeleteObject(dib);
}

LRESULT CALLBACK ControlPanel::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<ControlPanel*>(create->lpCreateParams);
        if (!self) return FALSE;
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    auto* self = reinterpret_cast<ControlPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    const LRESULT result = self->WndProc(msg, wParam, lParam);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (self->hwnd_ == hwnd) {
            self->hwnd_ = nullptr;
        }
    }
    return result;
}

LRESULT ControlPanel::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && visible_ && !suppressDeactivate_ && !sliderDragging_) {
                Hide(true);
            }
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd_, HWND_TOPMOST, suggested->left, suggested->top, suggested->right - suggested->left,
                             suggested->bottom - suggested->top, SWP_NOACTIVATE);
            }
            if (visible_) {
                Render();
            }
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                UpdateCursor();
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            lastMouse_ = POINT{x, y};
            if (sliderDragging_) {
                UpdateSliderFromPoint(activeSlider_, x, false);
                return 0;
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
            UpdateHover(x, y);
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (!sliderDragging_ && hoverId_ != kHitNone) {
                hoverId_ = kHitNone;
                lastMouse_ = POINT{-1, -1};
                Render();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            lastMouse_ = POINT{x, y};
            const Layout layout = ComputeLayout(dpi_);
            const int hit = HitTest(x, y, layout);
            if (hit == kHitSlider || hit == kHitPeekRadius) {
                sliderDragging_ = true;
                activeSlider_ = hit;
                pressedId_ = hit;
                hoverId_ = hit;
                SetCapture(hwnd_);
                UpdateSliderFromPoint(hit, x, false);
                return 0;
            }
            pressedId_ = hit;
            if (hit != kHitNone) {
                SetCapture(hwnd_);
            }
            Render();
            return 0;
        }

        case WM_LBUTTONUP: {
            if (!visible_) return 0;
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            lastMouse_ = POINT{x, y};
            if (sliderDragging_) {
                sliderDragging_ = false;
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                pressedId_ = kHitNone;
                UpdateSliderFromPoint(activeSlider_, x, true);
                return 0;
            }
            const Layout layout = ComputeLayout(dpi_);
            const int hit = HitTest(x, y, layout);
            const int pressed = pressedId_;
            pressedId_ = kHitNone;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            Render();
            if (hit != kHitNone && hit == pressed) {
                Invoke(hit);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (sliderDragging_) {
                sliderDragging_ = false;
                CommitActiveSlider();
            }
            if (pressedId_ != kHitNone) {
                pressedId_ = kHitNone;
                if (visible_) Render();
            }
            return 0;

        case WM_KEYDOWN: {
            const int vk = static_cast<int>(wParam);
            if (vk == VK_ESCAPE) {
                Hide(true);
                return 0;
            }
            const bool radius = activeSlider_ == kHitPeekRadius;
            const int lo = radius ? kMinPeekRadiusDip : kMinBlurDip;
            const int hi = radius ? kMaxPeekRadiusDip : kMaxBlurDip;
            const int step = radius ? 4 : 1;
            const int page = radius ? 32 : 8;
            const int current = radius ? state_.peekRadius : state_.blur;
            int value = current;
            bool handled = true;
            switch (vk) {
                case VK_LEFT:
                case VK_DOWN:
                    value = std::max(lo, current - step);
                    break;
                case VK_RIGHT:
                case VK_UP:
                    value = std::min(hi, current + step);
                    break;
                case VK_PRIOR:
                    value = std::min(hi, current + page);
                    break;
                case VK_NEXT:
                    value = std::max(lo, current - page);
                    break;
                case VK_HOME:
                    value = lo;
                    break;
                case VK_END:
                    value = hi;
                    break;
                default:
                    handled = false;
                    break;
            }
            if (handled) {
                if (value != current) {
                    if (radius) {
                        state_.peekRadius = value;
                        if (app_) app_->OnControlsPeekRadiusChanged(value, false);
                    } else {
                        state_.blur = value;
                        if (app_) app_->OnControlsBlurChanged(value, false);
                    }
                }
                return 0;
            }
            break;
        }

        case WM_DESTROY:
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

}  // namespace sb
