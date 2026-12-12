<p align="center">
  <img src="installer/wizard-small-116.png" width="88" alt="Glyphwall icon">
</p>

<h1 align="center">Glyphwall</h1>

<p align="center">
  A live wallpaper for Windows 10 and 11 that turns your desktop into moving ASCII art, dither, halftone or an old
  CRT screen, and reacts to your mouse.
</p>

<p align="center">
  <a href="https://github.com/febin-ani/glyphwall/releases/latest"><b>Download for Windows</b></a>
  &nbsp;·&nbsp; Free and open source &nbsp;·&nbsp; MIT licence
</p>

![Phosphor: green ASCII over a flowing field, drawn behind the desktop icons](docs/screenshots/phosphor.jpg)

| | |
| --- | --- |
| ![CRT terminal: amber ASCII with screen curvature, colour fringing and bloom](docs/screenshots/crt.jpg) | ![Neon gradient: a five-colour gradient with ASCII outlines](docs/screenshots/gradient.jpg) |
| **CRT terminal** | **Neon gradient** |
| ![Halftone press: black dots on paper on a 45 degree screen](docs/screenshots/halftone.jpg) | ![Game of Life drawn in ASCII with fading afterglow](docs/screenshots/life.jpg) |
| **Halftone press** | **Game of Life** |
| ![Ink trail: blue-noise dither with the cursor's wake dragged through it](docs/screenshots/ink-trail.jpg) | ![Blue noise: organic one-bit dither in pale blue](docs/screenshots/blue-noise.jpg) |
| **Ink trail** | **Blue noise** |

## Install

1. Download **Glyphwall-Setup-(version).exe** from the [latest release](https://github.com/febin-ani/glyphwall/releases/latest).
2. Run it and follow the steps. You can choose where to install it, whether to add a desktop shortcut, and whether
   Glyphwall starts when you sign in. No admin rights are needed unless you install it for all users.
3. Glyphwall starts straight away. Your desktop now moves.

Windows may show a blue "Windows protected your PC" screen the first time, because the installer is new and not
code-signed yet. Click **More info**, then **Run anyway**.

## Using it

Glyphwall lives in the notification area next to the clock. Click its **GW** icon for the menu.

- **Settings** opens the settings window, where every change shows on your desktop as you make it. On Windows 11
  (22H2 or later), the **Glass** switch at the bottom of its sidebar gives the window a frosted see-through backdrop.
- **Presets** switches between the built-in looks, and **Next preset** cycles through them.
- **Win + Alt + W** pauses and resumes the wallpaper at any time.
- **React to mouse** turns the cursor effects on or off.
- **Start with Windows** controls whether Glyphwall starts when you sign in.
- **Quit** stops Glyphwall and puts your normal wallpaper back.

![The Glyphwall settings window, showing the Effect page](docs/screenshots/settings.png)

### Use your own picture or video

Open **Settings**, go to **Source**, choose **Image or GIF** or **Video**, and pick a file. PNG, JPEG, BMP, TIFF,
animated GIFs and any video Windows can play (MP4, MOV, WMV and others) all work. Then press **Save as new** to keep
it as a preset of your own.

## What it can do

- **Looks:** ASCII art in any font and character set, one-bit dither, halftone dots, and ASCII outlines that follow
  the edges in the picture.
- **Colour:** a single colour, the picture's own colours, grayscale, or a gradient of up to 8 colours.
- **Screen effects:** CRT curvature, colour fringing, scanlines, bloom, film grain and vignette.
- **Moving scenes:** a flowing field, plasma, falling glyph rain and Conway's Game of Life, or your own pictures,
  GIFs and videos.
- **Mouse:** the picture can bend away from, towards or around your cursor, glow under it, ripple when you click,
  and leave a fading trail behind it. It never gets in the way of your icons or apps.
- **Several monitors:** each monitor can have its own preset.
- **Light on your PC:** it pauses by itself during fullscreen games and videos, presentations, on the lock screen
  and in battery saver, and slows down on battery or when you're not using the mouse.

## Built-in presets

| Preset | Look |
| --- | --- |
| Phosphor | Green terminal ASCII on a flowing field |
| Amber rain | Falling glyph rain in amber |
| Newsprint dither | Pale newspaper-style dither |
| Spectrum blocks | Shaded blocks in full colour |
| CRT terminal | Amber ASCII on a curved, glowing old monitor |
| Halftone press | Black print dots on paper |
| Blue noise | Soft pale blue grain |
| Game of Life | Conway's Game of Life; your cursor sows new cells |
| Ink trail | Warm grain with a long trail behind the cursor |
| Neon gradient | Neon colours with ASCII outlines |

You can change any of them in Settings, or save your changes as a new preset.

## Questions

**Will it slow down my games?** No. Glyphwall pauses whenever a fullscreen app or game is in front, and resumes when
you're back on the desktop.

**Does it drain my battery?** On battery it runs at a lower frame rate, and in battery saver it pauses completely.

**How do I uninstall it?** Open Windows **Settings → Apps → Installed apps**, find **Glyphwall** and choose
**Uninstall**. Your normal wallpaper comes back. You'll be asked whether to keep your own presets.

**Something looks wrong.** Please [open an issue](https://github.com/febin-ani/glyphwall/issues/new/choose) and say
which Windows version and graphics card you have.

> Glyphwall is still early (version 0.2). It's been used on Windows 11; Windows 10 and some multi-monitor setups
> haven't had much testing yet.

## Licence

MIT. See [LICENSE](LICENSE).
