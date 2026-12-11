# Glyphwall

A free, open-source live wallpaper for Windows 10 and 11 that renders your desktop background as real-time
ASCII art, ordered dither and film grain on the GPU, and reacts to your mouse.

![Phosphor, Amber rain, Newsprint dither and Spectrum blocks presets, each reacting to the cursor and a click ripple](docs/screenshots.png)

> **Status: pre-alpha (v0.1).** The engine builds and its shader has been checked in a browser port, but it has
> not yet been run on real Windows hardware. Expect rough edges, especially desktop embedding on Windows 11 24H2.
> See [Testing status](#testing-status).

## What works

- Draws behind the desktop icons (WorkerW embedding, classic and 24H2 layouts), across all monitors, with a
  different preset on each monitor if you like. Glyph sizes follow each monitor's own DPI.
- A settings window (tray, then Settings) edits every preset field with sliders, drop-downs and colour pickers,
  showing each change on the desktop as you make it.
- Effects: ASCII with any monospace font and any charset; one-bit dither with a 4x4 Bayer or blue-noise
  pattern; halftone dots on a rotatable screen; contrast, gamma, invert.
- Colour: a single colour on a background, the picture's own colours (with saturation), grayscale, or a
  gradient of 2 to 8 colours mapped by brightness. Cells can take a darkened copy of the colour beneath them as
  their background, the classic colour-ASCII look.
- Images and videos: "blend" mixes in the picture itself, and ASCII fades into the picture by itself as glyphs
  shrink below about 10 px, so the smallest sizes look like the image or video.
- ASCII outlines: edges in the picture are drawn with `-`, `|`, `/` and `\` along their direction.
- Post: CRT barrel curvature, chromatic fringing, RGB aperture-grille mask, bloom, animated film grain,
  scanlines, vignette.
- Sources: four procedural scenes (flow field, plasma, falling glyph rain, Conway's Game of Life), any image
  (PNG, JPEG, BMP, TIFF), animated GIFs, or any video Windows can play (MP4, MOV, WMV and so on), looping
  silently. Playback pauses whenever the wallpaper does.
- Game of Life: one board cell per glyph or dither block, with fading afterglow. The cursor sows new life where
  it passes, and gliders drop in now and then so the board never freezes.
- Mouse: repel, attract or vortex warp, spotlight, glow, click ripples, and a persistent wake that drags the
  picture along the cursor's path and fades over a few seconds. Only reacts over bare desktop, never steals
  clicks from icons or apps.
- Power: auto-pauses for fullscreen apps and games, presentation mode, battery saver, lock screen and Remote
  Desktop; caps at 30 fps on battery; drops to an idle frame rate after 30 s without mouse movement.
- Tray menu, Win+Alt+W to pause, start with Windows, Explorer-restart and GPU-reset recovery.
- Hot reload: edit a preset or the shader in any editor and the desktop updates on save.

Try the look in a browser first: open [`docs/preview.html`](docs/preview.html) (a WebGL port of the v0.1
shader; it does not have halftone, blue noise or the CRT and bloom post effects yet).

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
| Change the look | Tray, then Settings (or run `glyphwall.exe --settings`, which also works while it is running) |
| Pause or resume | Win+Alt+W, or the tray menu |
| Switch preset | Tray, then Presets or Next preset (all monitors) |
| Give one monitor its own preset | Tray, then the monitor's own submenu (shown with two or more monitors) |
| Edit the current preset as text | Tray, then Edit current preset (opens Notepad on the preset of the monitor you opened the menu on; saving applies it) |
| Turn mouse reactions off | Tray, then React to mouse |
| Start at login | Tray, then Start with Windows |
| See errors | Tray, then Open log (`%APPDATA%\Glyphwall\glyphwall.log`) |

Quitting restores your normal wallpaper.

## Presets

Presets are JSON files with the `.glyph` extension in `%APPDATA%\Glyphwall\presets`. The bundled ones are copied
there on first run; your edits are never overwritten. Comments (`//`) and trailing commas are allowed. Every
field is optional.

The settings window edits the same files. Its changes show live but are only written when you press Save (or
Save as new, which makes a copy named after the Name field); closing without saving puts the saved look back.
Saving rewrites the whole file, so comments in it are not kept.

```jsonc
{
  "version": 1,
  "name": "Phosphor",
  "source": { "type": "procedural", "scene": "flow", "speed": 1.0 },  // scene: flow | plasma | rain | life
  // or: "source": { "type": "image", "path": "C:\\Pictures\\photo.jpg" }  (relative to the presets folder)
  // or: "source": { "type": "image", "path": "loop.gif", "speed": 1.0 }    animated GIFs play; speed = rate
  // or: "source": { "type": "video", "path": "clip.mp4", "speed": 1.0 }
  "effect": { "type": "ascii", "charset": " .:-=+*#%@", "font": "Consolas", "cellSize": 14,
              "edges": 0.0,                 // outlines with - | / \ : 0 off .. 1 the most
              "blend": 0.0 },               // mix in the picture itself, 0..1
  // or: "effect": { "type": "dither", "pixelScale": 3, "pattern": "bayer" }    pattern: bayer | blue-noise
  // or: "effect": { "type": "halftone", "dotSize": 10, "angle": 45 }           angle in degrees
  "adjust": { "brightness": 0.0, "contrast": 1.25, "gamma": 1.0, "invert": false },
  "color":  { "mode": "mono", "foreground": "#39ff7a", "background": "#030a05",
              // mode: mono | source | grayscale | gradient
              "palette": ["#0b0b2b", "#5b2a86", "#e0457b", "#ffb347", "#fff5d6"],  // gradient, 2..8 colours
              "saturation": 1.0,            // source colours: 0 grey .. 2 vivid
              "cellBackground": 0.0 },      // fill cells with the darkened colour beneath, 0..1
  "post":   { "grain": 0.06, "scanlines": 0.18, "vignette": 0.35,
              "bloom": 0.0, "bloomThreshold": 0.6,                    // bloom 0..3, threshold 0..0.95
              "curvature": 0.0, "chromatic": 0.0, "mask": 0.0 },      // CRT, each 0..1
  "mouse":  { "mode": "repel", "radius": 200, "strength": 1.0, "ripples": true,  // mode: repel | attract | vortex | none
              "rippleSpeed": 650, "spotlight": 0.35, "glow": 0.6,
              "trail": 0.0, "trailDecay": 1.2 },                       // wake strength 0..3, fade in seconds
  "fps": 60,
  "idleFps": 10
}
```

`charset` runs from darkest to brightest. Sizes (`cellSize`, `pixelScale`, `dotSize`, `radius`, `rippleSpeed`)
are in logical pixels and scale with display DPI. Out-of-range values are clamped. For the `life` scene,
`speed` sets the pace: 1.0 is 10 generations a second.

Videos are decoded with Media Foundation on a background thread and scaled to at most 1920 px. Decoding uses the
CPU, so a 1080p clip costs noticeably more than a procedural scene. Animated GIFs are decoded up front, fully
composited (frame offsets, transparency, disposal), and scaled down if all frames together would exceed 384 MB.
Video and GIF presets keep their frame rate when the desktop is idle.

Blue noise is the stand-in for error-diffusion dithering: true error diffusion is serial and cannot run in a pixel
shader, so Glyphwall thresholds against a 64x64 void-and-cluster blue-noise map (built at startup), which gives
the same organic, crosshatch-free grain.

Your choices are kept in `%APPDATA%\Glyphwall\state.json`: `preset` for every monitor, and `monitors` mapping a
monitor's device name (such as `\\.\DISPLAY2`) to its own preset. A monitor whose preset was deleted falls back
to the default.

## How it works

```
glyphwall.exe (one process, one thread)
├─ DesktopHost    sends 0x052C to Progman, parents the render window behind the icon view
├─ Surfaces       one per monitor: its own preset, glyph atlas at its DPI, media and simulation state
├─ Renderer       Direct3D 11, one flip-model swap chain over the virtual screen; each surface draws into its
│                 own viewport
│   └─ shaders/glyphwall.hlsl   TrailMain: cursor wake, 1/8-res velocity + heat field (ping-pong)
│                               LifeMain:  one Game of Life generation per step (ping-pong)
│                               EdgeMain:  ASCII outlines, one texel per glyph cell
│                               PSMain:   source → levels → mouse field → ASCII/dither/halftone → colour mode
│                                         → blend with the picture
│                               PostMain: CRT curve → fringing → bloom (scene mips) → mask → grain, vignette
├─ GlyphAtlas     bakes the charset with GDI into an 8-bit texture strip
├─ BlueNoise      void-and-cluster threshold map for the blue-noise dither
├─ ImageSource    WIC decode for still images and animated GIFs
├─ VideoPlayer    Media Foundation source reader on a worker thread, frames handed over as they come due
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
| Unit tests (JSON reader, preset parsing and writing, colour modes and palettes, blue noise, GIF timing, state file, bundled presets) | 174 checks pass; every bundled preset survives a save unchanged |
| MinGW-w64 native build on Windows (WinLibs GCC 16) | Builds with no warnings |
| MSVC build | Runs in CI on push (`.github/workflows/build.yml`) |
| Running on Windows 11 24H2 (AMD Radeon iGPU, 1536x864) | Draws behind the icons; Phosphor, CRT terminal, Halftone press, Blue noise, Game of Life and Ink trail checked by screenshot; a test GIF (partial frames, transparency, disposal) and a test H.264 MP4 play and loop correctly; mouse repel and spotlight respond; about 23-27% of the iGPU at 60 fps, under 1% CPU |
| Per-monitor presets | Checked on one screen split into three surfaces with `GLYPHWALL_SPLIT_MONITORS=3` (Phosphor, CRT terminal and Game of Life side by side) |
| Settings window | Checked at 125% scaling: live glyph size, effect and curvature changes; Save as new; closing without saving restores the file's look and leaves the file untouched |
| Colour modes, outlines, blending | Checked on a generated test card and the test video: source colours with cell backgrounds, grayscale, a six-colour gradient on video, outlines in the right direction around curves and straight edges, and the smallest glyph size showing the picture itself. Outlines add about half a point of GPU (Neon gradient: 27.5% with, 27.0% without) |
| Running on Windows 10, real multiple monitors, mixed DPI, dark mode for the settings window | Not yet done |

## Roadmap

Done: halftone, blue-noise dither, CRT and bloom; the cursor wake and the Game of Life scene; video and animated
GIF sources; per-monitor presets; the settings window. Next: real multi-monitor and Windows 10 testing, an
installer, and bringing the new effects to the browser preview.

To try the per-monitor code on a single screen, start Glyphwall with the environment variable
`GLYPHWALL_SPLIT_MONITORS` set to 2, 3 or 4: each monitor is split into that many side-by-side surfaces.

## Licence

MIT. See [LICENSE](LICENSE).
