# ScreenBlur

**A floating pane of frosted glass for Windows.** Put it over any part of your screen and whatever is behind it turns into real-time blurred glass. The pane is always on top, can be dragged and resized freely, and can be locked so mouse clicks pass straight through to the app underneath.

Every adjustable pane carries a clearly visible **Menu** button, and the tray icon opens the same controls panel, so nothing is hidden behind right-click. Two optional pointer modes are available: **Dodge mouse** makes the pane's bottom edge float just above your cursor, and **Peek mode** unblurs a configurable circle around the cursor so you can read what is underneath. They are mutually exclusive.

![ScreenBlur icon](assets/icon_preview.png)

## Quick start

Run **`dist\ScreenBlur.exe`**. There is nothing to install and no administrator rights are needed.

On first launch a single glass pane appears near the middle of the monitor under your mouse, with a thin blue outline and a **Menu** pill in its top-right corner. Drag the pane over something you want to blur, then click **Menu** to open the controls.

The app lives in the notification area (system tray). Left-click the tray icon to open the controls panel, or right-click it for a compact menu of quick commands.

## Using it

**Adjust mode** (blue outline, visible Menu button)

| Action | Result |
| --- | --- |
| Click **Menu** in the pane's top-right corner | Open the controls panel for blur, glass style, mouse dodge and pane actions |
| Right-click the pane | Same as clicking **Menu** |
| Drag inside the pane | Move it |
| Drag an edge or corner | Resize it |
| Hold `Alt` while dragging | Temporarily turn off edge snapping |

While adjusting, panes never take keyboard focus away from the app underneath. Edges snap to other panes, monitor work-area edges and centre lines.

**Locked mode** (click-through)

The outline and Menu button disappear and the pane ignores the mouse completely, so you can keep typing, clicking and scrolling in the apps underneath. Lock or unlock with `Ctrl+Alt+L`, from the controls panel, or from the tray's right-click menu.

If you press **Lock panes** inside the controls panel, the panel stays open so you can change a setting or unlock again straight away. Once the panel is closed, left-click the tray icon or press `Ctrl+Alt+L` to get back to the controls. `Ctrl+Alt+L` while panes are hidden shows them again and unlocks them. Starting `ScreenBlur.exe` a second time also brings the panes back and unlocks them.

## Controls panel

Click **Menu** on a pane, right-click a pane, or left-click the tray icon.

- **Blur strength slider** — continuous from `Off` (0 px) through very subtle values below the old Light preset, up to 64 px. Labelled ticks show `0`, `Light 12`, `Medium 24`, `Strong 40` and `Heavy 64`; the numeric badge shows the exact value. Changes preview live while you drag.
- **Glass style** — segmented buttons for **Clear**, **Frost**, **Smoke** and **Midnight**, applied live.
- **Dodge mouse** — switch that turns on mouse dodge mode (see below for how it behaves and how to turn it off).
- **Peek mode** — switch that unblurs a circle around your pointer (see below). Turning it on switches dodge off, and turning dodge on switches peek off.
- **Peek radius** — slider from 24 px to 320 px for the size of the clear circle, with the current value shown in a badge. It previews live while Peek mode is on; while Peek mode is off the row is dimmed but still adjustable.
- **Lock panes (click-through)** / **Unlock panes**
- **+ New pane** — adds another independent pane (up to eight) and unlocks existing panes so everything can be repositioned.
- **Remove pane** — removes the pane the panel was opened from (enabled when more than one pane exists).
- **Hide panes** / **Show panes** — the panel stays open while panes are hidden.
- **Start with Windows** checkbox
- **Exit**
- **?** opens About & hotkeys; **×** or clicking outside closes the panel.

The panel opens next to the pane's Menu button and flips above or shifts sideways when close to a screen edge.

Keyboard slider control: click or drag a slider to make it active, then use `←`/`→` (blur: 1 px, peek radius: 4 px), `Page Up`/`Page Down` (blur: 8 px, peek radius: 32 px), `Home`/`End`; `Esc` closes the panel.

**Global hotkeys**

| Hotkey | Action |
| --- | --- |
| `Ctrl+Alt+L` | Adjust panes / lock (click-through) |
| `Ctrl+Alt+H` | Show / hide all panes |
| `Ctrl+Alt+N` | Add another pane |
| `Ctrl+Alt+D` | Toggle mouse dodge mode |
| `Ctrl+Alt+P` | Toggle peek mode |

**Tray**

- Left-click: open the controls panel.
- Right-click: quick menu with Open controls, Adjust panes, Show panes, New pane, a Glass style submenu, checked **Dodge mouse** (`Ctrl+Alt+D`) and **Peek around mouse** (`Ctrl+Alt+P`) items, Start with Windows, About & hotkeys, and Exit.

Blur strength is shared by all panes and is adjusted with the slider in the controls panel. Glass style, dodge mode and peek mode are shared as well; glass style can also be changed from the tray's right-click menu. Settings, pane positions, dodge mode, peek mode, peek radius and the lock state are saved to `%APPDATA%\ScreenBlur\settings.ini`.

## Mouse dodge mode

Turn it on with the **Dodge mouse** switch in the controls panel, with `Ctrl+Alt+D`, or from the tray's right-click menu.

- The bottom edge of each pane floats **28 px above your pointer** whenever the pointer is horizontally within that pane and at or below its top edge. The top edge and width never move.
- Move the pointer **up** (toward the bottom edge) and the edge retracts, reducing the pane's height.
- Move the pointer **down** and the edge follows, letting the pane extend again — up to its saved full height.
- Move the pointer **outside the pane's columns** (left or right), or above the pane's top edge, and the pane relaxes back to its full height.
- The pane stops shrinking at its minimum height (120 DIP). Motion is smoothed over a few frames instead of snapping.
- Dodge works in **both adjust and locked/click-through mode**. While the controls panel is open, dodging pauses so the pane holds still while you adjust it. While you are dragging or resizing a pane, dodging pauses for that pane; saved positions always keep the full resting rectangle, never a temporarily shrunk height.

### How to turn dodge off

This is deliberately visible in several places whenever dodge is on:

1. **Click the blue badge on the pane.** In adjust mode every pane shows a pill in its top-left corner reading **“Dodge ON · click to turn off”**. Clicking it immediately switches dodge off and restores the pane's full height. (If a pane is too narrow for both pills, the badge tucks just below the Menu pill.)
2. **Controls panel.** Click **Menu** on a pane or left-click the tray icon, then switch **Dodge mouse** off.
3. **Hotkey.** Press `Ctrl+Alt+D` to toggle dodge off from anywhere.
4. **Tray icon.** Right-click it; **Dodge mouse** is checked while active. The tray tooltip also reports “Dodge ON”.

When panes are **locked (click-through)**, the badge cannot be clicked by design, so it becomes click-through as well and changes its text to **“Dodge ON · Ctrl+Alt+D to turn off”**. Use `Ctrl+Alt+D` or open the controls panel from the tray icon to switch it off while locked.

## Peek mode

Peek mode turns the frosted glass into a lens: wherever the pointer rests over a pane, a soft circle around it shows the **unblurred, untinted capture** instead of the frosted glass, with a subtle highlight ring around the clear area. Everything outside the circle stays blurred as usual. It works in both adjust mode and locked/click-through mode.

- **Toggle it on/off** with the **Peek mode** switch in the controls panel, with `Ctrl+Alt+P`, or from the tray's right-click menu. While active the tray tooltip reports “Peek ON” and the tray menu item is checked.
- **Radius** is configurable from **24 px to 320 px** with the **Peek radius** slider in the controls panel (default 120 px). Drag it while Peek mode is on to see the lens resize live; the numeric badge shows the exact radius. If the circle is larger than the pane, it is simply clipped to the pane's rounded edges.
- The lens follows the pointer without needing a click. Leaving the pane removes the lens. While the controls panel is open, peek keeps following the pointer so the radius slider previews live.
- **Peek and dodge are mutually exclusive.** Turning Peek mode on automatically switches Dodge mouse off (and restores a dodged pane to full height first); turning Dodge mouse on automatically switches Peek mode off. The saved settings and tray menu enforce the same rule.
- To switch peek off: flip **Peek mode** off in the controls panel, press `Ctrl+Alt+P`, or untick **Peek around mouse** in the tray's right-click menu.

## How it works

ScreenBlur is a native C++20 Win32 app with no external runtime dependencies.

1. Each pane captures its monitor with **Windows.Graphics.Capture** (cursor and yellow capture border disabled) while excluding itself from capture with `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)`. That self-exclusion makes it possible to blur the *real* desktop without recursively capturing the glass pane. The Menu button and controls panel are excluded the same way, so ScreenBlur's own UI never shows up in its glass or in your captures.
2. Captured frames are copied to a GPU texture and reduced to a quarter-resolution crop of the pane area with a 4x4 box downsample.
3. A separable 65-tap Gaussian blur runs at quarter resolution. The final composite pass upsamples it and applies the glass tint, fine grain, rounded corners, an inner rim highlight, an optional adjusting outline and a subtle accent. In peek mode this same pass also samples the untouched full-resolution capture inside a soft circle around the pointer (with a faint highlight ring) and blends it over the frosted result.
4. The result is presented through a per-pane flip-model swap chain with premultiplied alpha, hosted by **DirectComposition** on a borderless, always-on-top, no-activate `WS_POPUP` window.
5. In locked mode the pane adds `WS_EX_LAYERED | WS_EX_TRANSPARENT`, which makes it click-through without affecting the rendered glass. The visible Menu pill and the blue Dodge ON badge are small independent topmost layered windows that re-assert themselves above the pane; in locked mode the badge adds `WS_EX_TRANSPARENT` so it stays visible but click-through. The controls panel is a topmost, per-pixel-alpha layered window custom drawn with GDI+ (rounded cards, gradient slider, toggle switch, crisp hover/pressed states, drop shadow).
6. A 12 ms pointer timer reads the cursor position and drives both pointer modes. For **dodge**, each pane keeps its resting rectangle separately from its displayed rectangle and animates only the displayed bottom edge toward `clamp(cursor.y - 28 px, top + minHeight, restingBottom)` while the pointer is in the pane's columns, calling `SetWindowPos` only when the rounded bottom changes. Dodge pauses while the controls panel is open or a pane is being dragged. For **peek**, the same tick updates each pane's lens centre (in window pixels) and requests a re-render only when the pointer moves over that pane; the radius comes from the settings and is passed to the composite shader in physical pixels. Enabling one mode always turns the other off, and the timer stops when both are off.

The capture is frame-driven: on a static screen nothing is redrawn and the renderer sits idle. While dragging, the cached capture is re-sampled immediately for the new pane position, so the glass moves in step with the pointer. The blur is `exp(-x^2 / 2σ²)` applied to real pixels, so text underneath genuinely becomes unreadable as blur strength rises; it is not a translucent flat colour.

## Requirements

- Windows 11 (recommended) or Windows 10 version 2004 or later, x64
- A Direct3D 11 capable GPU
- Windows Graphics Capture available (standard on supported Windows 10/11 installs)
- No administrator privileges

## Limitations and notes

- **Protected content** (DRM video, some banking/secure windows) is blacked out by Windows in any screen capture; ScreenBlur cannot blur what Windows refuses to show to capture APIs.
- Each pane is captured from **one monitor at a time**. When you finish dragging, a pane is snapped fully onto the monitor under its centre. For a wall of glass across several displays, add one pane per display.
- **HDR** desktops are tone-mapped by Windows Graphics Capture into SDR for the captured feed.
- Exclusive-fullscreen games and the UAC secure desktop sit above normal topmost windows.
- The glass panes, their Menu buttons and the controls panel are hidden from screen captures and screen sharing (the same protection that prevents capture feedback). They are visible on the physical display. If you need to show controls while sharing your screen, mention this limitation.
- No audio, telemetry, network access or background service is involved.

## Building from source

Prerequisites:

- Visual Studio 2022 with the **Desktop development with C++** workload (MSVC v143, Windows 10/11 SDK)
- CMake 3.24 or newer (bundled with Visual Studio)
- Python 3 with Pillow only if you want to regenerate `assets\screenblur.ico` via `tools\make_icon.py`

From the repository root:

```powershell
.\build.ps1            # configure + Release build, copies dist\ScreenBlur.exe
.\build.ps1 -Clean     # rebuild from scratch
```

The CMake project uses the Visual Studio 17 2022 generator (`-A x64`) and links the C runtime statically, so `ScreenBlur.exe` is a single self-contained file.

### Releases and GitHub Actions

`.github/workflows/build.yml` builds a Release executable on `windows-latest` for every push to `master`/`main`, every pull request, and manual `workflow_dispatch` runs. The **build job** has `contents: read` only and uploads a `ScreenBlur-windows-x64.zip` artifact containing `ScreenBlur.exe`, `README.md` and `LICENSE`.

To publish a GitHub Release, push a version tag:

```powershell
git tag v1.0.0
git push origin v1.0.0
```

A tag matching `v*` also runs a separate **release job** on `ubuntu-latest`. That job is the only one with `contents: write`; it contains just two steps — download the build artifact and publish it with `softprops/action-gh-release` — and the write token is passed only to the publish step. Repository code, `build.ps1` and the PowerShell build steps never execute in that job or receive a write-capable token. The release gets `ScreenBlur-v1.0.0-windows-x64.zip` and generated release notes.

GitHub Actions permissions are scoped per job, not per step inside a job, so splitting publishing into its own job is the narrowest way to grant release rights with the built-in `GITHUB_TOKEN`.

### Project layout

| Path | Purpose |
| --- | --- |
| `src/main.cpp` | Entry point, DPI awareness, WinRT apartment, fatal-error dialog |
| `src/app.*` | Host window, tray icon, quick menu, hotkeys, single instance, persistence, startup entry, controls state |
| `src/pane.*` | Per-pane window, hit testing, dragging/resizing/snapping, capture + render orchestration, Menu button update |
| `src/ui.*` | Visible Menu pill, blue Dodge ON badge, and GDI+ controls panel (sliders, glass styles, pointer-mode switches, actions, layered windows) |
| `src/capture.*` | Monitor capture session (Windows.Graphics.Capture) with GPU frame copy |
| `src/gfx.*` | Shared D3D11 device, HLSL blur/composite shaders, DirectComposition swap chain |
| `src/settings.*` | INI persistence, blur range/presets, glass style definitions |
| `src/common.*` | Formatting, diagnostics, DPI helpers |
| `src/screenblur.rc`, `src/app.manifest` | Icon, manifest, version information |
| `assets/screenblur.ico` | Multi-size app/tray icon |
| `tools/make_icon.py` | Generates the icon artwork |
| `build.ps1`, `CMakeLists.txt` | Local build scripts |
| `.github/workflows/build.yml` | GitHub Actions: Windows build, zip artifact, tag-driven GitHub Release |
| `LICENSE` | MIT license |

### Developer diagnostics

Set `SCREENBLUR_LOG` to a file path to get a diagnostic log, and/or `SCREENBLUR_SNAPSHOT_DIR` to a directory to save BMP previews of each pane's latest rendered glass frame plus the rendered Menu pill, dodge badge and controls panel (the real windows are excluded from normal screen capture, so these previews are handy for inspecting the UI and peek lens).

## Settings file

`%APPDATA%\ScreenBlur\settings.ini` is created on first run:

```ini
[General]
version=1
; Gaussian sigma in DIPs, 0-64 (0 = off, 12 = Light, 24 = Medium, 40 = Strong, 64 = Heavy)
blur=24
; 0 Clear, 1 Frost, 2 Smoke, 3 Midnight
style=1
; 1 adjusting, 0 locked (click-through)
interactive=1
; 1 mouse dodge mode on (never together with peek), 0 off
dodge=0
; 1 peek mode on (never together with dodge), 0 off
peek=0
; peek lens radius in DIPs, 24-320
peekRadius=120
; rounded corner radius in DIPs, 0-40
cornerRadius=18

[Panes]
count=1
; left,top,width,height in physical pixels
pane0=850,426,860,540
```

Delete the file to return to first-run defaults (Medium blur, Frost glass). The "Start with Windows" option is stored separately in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

## Credits

Built with **DeepSeek V4.1**.

## License

MIT — see [LICENSE](LICENSE).
