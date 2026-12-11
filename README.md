# Glyphwall

A free, open-source live wallpaper for Windows 10 and 11 that renders your desktop background as real-time
ASCII art, ordered dither and film grain on the GPU, and reacts to your mouse.

![Phosphor, Amber rain, Newsprint dither and Spectrum blocks presets, each reacting to the cursor and a click ripple](docs/screenshots.png)

> **Status: pre-alpha (v0.1).** The engine builds and its shader has been checked in a browser port, but it has
> not yet been run on real Windows hardware. Expect rough edges, especially desktop embedding on Windows 11 24H2.
> See [Testing status](#testing-status).

## What works in v0.1

- Draws behind the desktop icons (WorkerW embedding, classic and 24H2 layouts), across all monitors.
- Effects: ASCII with any monospace font and any charset, 4x4 Bayer ordered dither, contrast, gamma, invert.
- Colour: mono (foreground and background) or source colour.
- Post: animated film grain, scanlines, vignette.
- Sources: three procedural scenes (flow field, plasma, falling glyph rain) or any still image (PNG, JPEG, BMP,
  TIFF, GIF first frame).
- Mouse: repel, attract or vortex warp, spotlight, glow, and click ripples. Only reacts over bare desktop, never
  steals clicks from icons or apps.
- Power: auto-pauses for fullscreen apps and games, presentation mode, battery saver, lock screen and Remote
  Desktop; caps at 30 fps on battery; drops to an idle frame rate after 30 s without mouse movement.
- Tray menu, Win+Alt+W to pause, start with Windows, Explorer-restart and GPU-reset recovery.
- Hot reload: edit a preset or the shader in any editor and the desktop updates on save.

Try the look in a browser first: open [`docs/preview.html`](docs/preview.html) (a WebGL port of the same shader).

## Build

Requirements: Windows 10 SDK and CMake 3.20 or later. Output is a single `glyphwall.exe` with `shaders\` and
`presets\` folders next to it.

**Visual Studio 2022**

```
cmake -S . -B build -A x64
cmake --build build --config Release
build\Release\glyphwall.exe
```

**MinGW-w64 cross-compile from Linux**

```
sudo apt install g++-mingw-w64-x86-64-posix
cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
```

**Unit tests** (portable, run anywhere)

```
cmake -S tests -B build-tests
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

## Use

Run `glyphwall.exe`. It lives in the notification area; right-click (or left-click) the icon for the menu.

| Action | How |
| --- | --- |
| Pause or resume | Win+Alt+W, or the tray menu |
| Switch preset | Tray, then Presets or Next preset |
| Edit the current preset | Tray, then Edit current preset (opens Notepad; saving applies it) |
| Turn mouse reactions off | Tray, then React to mouse |
| Start at login | Tray, then Start with Windows |
| See errors | Tray, then Open log (`%APPDATA%\Glyphwall\glyphwall.log`) |

Quitting restores your normal wallpaper.

## Presets

Presets are JSON files with the `.glyph` extension in `%APPDATA%\Glyphwall\presets`. The bundled ones are copied
there on first run; your edits are never overwritten. Comments (`//`) and trailing commas are allowed. Every
field is optional.

```jsonc
{
  "version": 1,
  "name": "Phosphor",
  "source": { "type": "procedural", "scene": "flow", "speed": 1.0 },  // scene: flow | plasma | rain
  // or: "source": { "type": "image", "path": "C:\\Pictures\\photo.jpg" }  (relative to the presets folder)
  "effect": { "type": "ascii", "charset": " .:-=+*#%@", "font": "Consolas", "cellSize": 14 },
  // or: "effect": { "type": "dither", "pixelScale": 3 }
  "adjust": { "brightness": 0.0, "contrast": 1.25, "gamma": 1.0, "invert": false },
  "color":  { "mode": "mono", "foreground": "#39ff7a", "background": "#030a05" },  // mode: mono | source
  "post":   { "grain": 0.06, "scanlines": 0.18, "vignette": 0.35 },
  "mouse":  { "mode": "repel", "radius": 200, "strength": 1.0, "ripples": true,  // mode: repel | attract | vortex | none
              "rippleSpeed": 650, "spotlight": 0.35, "glow": 0.6 },
  "fps": 60,
  "idleFps": 10
}
```

`charset` runs from darkest to brightest. Sizes (`cellSize`, `pixelScale`, `radius`, `rippleSpeed`) are in
logical pixels and scale with display DPI. Out-of-range values are clamped.

## How it works

```
glyphwall.exe (one process, one thread)
├─ DesktopHost    sends 0x052C to Progman, parents the render window behind the icon view
├─ Renderer       Direct3D 11, flip-model swap chain, one full-screen pixel shader pass
│   └─ shaders/glyphwall.hlsl   source → levels → mouse field → ASCII/dither → colour → post
├─ GlyphAtlas     bakes the charset with GDI into an 8-bit texture strip
├─ ImageSource    WIC decode for still images
├─ PowerMonitor   fullscreen, battery, lock and RDP checks once per second
└─ Tray           notification icon and menu
```

The cursor is read globally with `GetCursorPos`; clicks come from Raw Input (`RIDEV_INPUTSINK`), so no global
hook is installed. The wallpaper window is disabled and returns `HTTRANSPARENT`, so the icon view keeps every click.

## Testing status

| Check | Result |
| --- | --- |
| MinGW-w64 cross-compile, `-Wall -Wextra` | Builds with no warnings; imports only system DLLs |
| HLSL syntax (DXC) | Both entry points compile |
| Unit tests (JSON reader, preset parsing, bundled presets) | 45 checks pass |
| Shader look and mouse response | Verified through the WebGL port in headless Chromium |
| MSVC build | Runs in CI on push (`.github/workflows/build.yml`) |
| Running on Windows 10 / 11 | **Not yet done.** First priority for the next phase |

## Roadmap

v0.1 covers Phase 0 and the first slices of Phases 1 and 2 of the plan. Next: video and GIF sources,
error-diffusion dither, halftone, CRT and bloom, a persistent mouse-trail field, Game of Life scene,
per-monitor presets, and a WinUI 3 settings app with live preview.

## Licence

MIT. See [LICENSE](LICENSE).
