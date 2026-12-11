#pragma once
// A .glyph preset: one complete wallpaper look. Strings are UTF-8. Portable C++ so it can be unit-tested.
#include <string>
#include <vector>

namespace glyphwall {

enum class SourceType { Procedural = 0, Image = 1, Video = 2 };
enum class Scene { Flow = 0, Plasma = 1, Rain = 2, Life = 3 };
enum class Effect { Ascii = 0, Dither = 1, Halftone = 2 };
enum class DitherPattern { Bayer = 0, BlueNoise = 1 };
enum class ColorMode { Mono = 0, Source = 1, Grayscale = 2, Gradient = 3 };
enum class MouseMode { None = 0, Repel = 1, Attract = 2, Vortex = 3 };

struct Rgb {
  float r = 0, g = 0, b = 0;
};

struct Preset {
  static constexpr int kVersion = 1;
  static constexpr int kMaxPalette = 8;

  std::string name = "Untitled";

  // source
  SourceType sourceType = SourceType::Procedural;
  Scene scene = Scene::Flow;
  std::string imagePath;  // image or video file; relative paths resolve against the preset's folder
  float speed = 1.0f;     // scene pace, or playback rate for videos and animated GIFs

  // effect
  Effect effect = Effect::Ascii;
  std::string charset = " .:-=+*#%@";  // dark to bright
  std::string font = "Consolas";
  float cellSize = 14.0f;   // glyph height in logical px (scaled by DPI)
  float pixelScale = 3.0f;  // dither block size in logical px
  DitherPattern ditherPattern = DitherPattern::Bayer;
  float dotSize = 10.0f;      // halftone cell size in logical px
  float angle = 45.0f;        // halftone screen angle in degrees
  float edges = 0.0f;         // ASCII: draw outlines with - | / \ (0 off, 1 the most outlines)
  float blend = 0.0f;         // mix in the picture itself; ASCII also does this by itself at tiny glyph sizes

  // adjust
  float brightness = 0.0f;
  float contrast = 1.1f;
  float gamma = 1.0f;
  bool invert = false;

  // color
  ColorMode colorMode = ColorMode::Mono;  // mono: foreground on background; source: the picture's own colours;
                                         // grayscale; gradient: `palette` mapped by brightness
  Rgb foreground{0.2f, 1.0f, 0.4f};
  Rgb background{0.01f, 0.03f, 0.02f};
  std::vector<Rgb> palette = DefaultPalette();  // 2 to kMaxPalette colours, dark to bright
  float saturation = 1.0f;      // source colours: 0 grey, 1 as is, 2 vivid
  float cellBackground = 0.0f;  // fill each cell's background with the darkened colour beneath it

  static std::vector<Rgb> DefaultPalette();

  // post
  float grain = 0.06f;
  float scanlines = 0.12f;
  float vignette = 0.3f;
  float bloom = 0.0f;           // glow added around bright areas
  float bloomThreshold = 0.6f;  // brightness where bloom starts
  float curvature = 0.0f;       // CRT barrel distortion
  float chromatic = 0.0f;       // colour fringing towards the edges
  float mask = 0.0f;            // RGB aperture-grille mask

  // mouse
  MouseMode mouseMode = MouseMode::Repel;
  float mouseRadius = 180.0f;  // logical px
  float mouseStrength = 1.0f;
  bool ripples = true;
  float rippleSpeed = 600.0f;  // logical px per second
  float spotlight = 0.35f;
  float glow = 0.5f;
  float trail = 0.0f;       // strength of the persistent wake the cursor leaves; 0 is off
  float trailDecay = 1.2f;  // seconds for the wake to fade to about a third

  // pacing
  int fps = 60;
  int idleFps = 10;
};

// Parses preset JSON. Missing fields keep their defaults; out-of-range values are clamped.
// Returns false (and sets `error`) only when the JSON itself is malformed.
bool ParsePreset(const std::string& jsonText, Preset* out, std::string* error);

// Parses "#rgb" or "#rrggbb". Returns false on bad input.
bool ParseHexColor(const std::string& text, Rgb* out);

// "#rrggbb" for a colour.
std::string HexColor(const Rgb& color);

// Writes every field of `preset` as .glyph JSON that ParsePreset reads back to the same preset. Comments in the
// file it replaces are not kept.
std::string SerializePreset(const Preset& preset);

}  // namespace glyphwall
