// Portable unit tests for the JSON reader and preset parsing. Runs on Windows and Linux:
//   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/animation.h"
#include "../src/app_state.h"
#include "../src/blue_noise.h"
#include "../src/json.h"
#include "../src/preset.h"

using namespace glyphwall;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                     \
  do {                                                                  \
    ++g_checks;                                                         \
    if (!(cond)) {                                                      \
      ++g_failures;                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
    }                                                                   \
  } while (0)

static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static void TestJsonBasics() {
  json::Value v;
  std::string err;
  CHECK(json::Parse(R"({"a": 1.5, "b": true, "c": "hi", "d": [1, 2], "e": {"f": null}})", &v, &err));
  CHECK(v["a"].AsNumber(0) == 1.5);
  CHECK(v["b"].AsBool(false));
  CHECK(v["c"].AsString("") == "hi");
  CHECK(v["d"].array.size() == 2);
  CHECK(v["e"]["f"].type == json::Value::Type::Null);
  CHECK(v["missing"]["deeper"].AsNumber(7) == 7);
}

static void TestJsonCommentsAndTrailingCommas() {
  json::Value v;
  std::string err;
  CHECK(json::Parse("// header\n{\n  \"a\": 1, // note\n  \"b\": [1, 2,],\n}\n", &v, &err));
  CHECK(v["a"].AsNumber(0) == 1);
  CHECK(v["b"].array.size() == 2);
}

static void TestJsonUnicode() {
  json::Value v;
  std::string err;
  CHECK(json::Parse(R"({"s": "░█ 😀 \"q\" \\"})", &v, &err));
  CHECK(v["s"].string == "\xE2\x96\x91\xE2\x96\x88 \xF0\x9F\x98\x80 \"q\" \\");
  CHECK(!json::Parse(R"({"s": "\ud83d"})", &v, &err));  // lone surrogate
}

static void TestJsonErrors() {
  json::Value v;
  std::string err;
  CHECK(!json::Parse("{\n\"a\": }", &v, &err));
  CHECK(err.find("line 2") != std::string::npos);
  CHECK(!json::Parse("{\"a\": 1} extra", &v, &err));
  CHECK(!json::Parse("\"unterminated", &v, &err));
  std::string deep(200, '[');
  CHECK(!json::Parse(deep, &v, &err));
}

static void TestHexColor() {
  Rgb c;
  CHECK(ParseHexColor("#ff8000", &c) && Near(c.r, 1.0f) && Near(c.g, 128 / 255.0f) && Near(c.b, 0));
  CHECK(ParseHexColor("#0f0", &c) && Near(c.g, 1.0f) && Near(c.r, 0));
  CHECK(!ParseHexColor("#12345", &c));
  CHECK(!ParseHexColor("#gggggg", &c));
}

static void TestPresetDefaultsAndClamping() {
  Preset p;
  std::string err;
  CHECK(ParsePreset("{}", &p, &err));
  CHECK(p.effect == Effect::Ascii && p.mouseMode == MouseMode::Repel && p.fps == 60);

  CHECK(ParsePreset(R"({
    "source": {"type": "image"},
    "effect": {"type": "DITHER", "cellSize": 1000, "charset": ""},
    "mouse": {"mode": "off", "radius": -5},
    "fps": 1000, "idleFps": 500
  })", &p, &err));
  CHECK(p.sourceType == SourceType::Procedural);  // image without a path falls back
  CHECK(p.effect == Effect::Dither);
  CHECK(p.cellSize == 64.0f);
  CHECK(p.charset == " #");
  CHECK(p.mouseMode == MouseMode::None);
  CHECK(p.mouseRadius == 20.0f);
  CHECK(p.fps == 240 && p.idleFps == 60);

  CHECK(!ParsePreset("[1, 2]", &p, &err));
  CHECK(!ParsePreset("{", &p, &err));
}

static void TestPhaseAEffects() {
  Preset p;
  std::string err;
  CHECK(ParsePreset("{}", &p, &err));
  CHECK(p.ditherPattern == DitherPattern::Bayer);
  CHECK(p.bloom == 0.0f && p.curvature == 0.0f && p.chromatic == 0.0f && p.mask == 0.0f);

  CHECK(ParsePreset(R"({
    "effect": { "type": "Halftone", "dotSize": 1000, "angle": 15 },
    "post": { "bloom": 9, "bloomThreshold": 2, "curvature": 0.4, "chromatic": -1, "mask": 0.5 }
  })", &p, &err));
  CHECK(p.effect == Effect::Halftone);
  CHECK(p.dotSize == 64.0f);
  CHECK(Near(p.angle, 15.0f));
  CHECK(p.bloom == 3.0f);
  CHECK(Near(p.bloomThreshold, 0.95f));
  CHECK(Near(p.curvature, 0.4f));
  CHECK(p.chromatic == 0.0f);
  CHECK(Near(p.mask, 0.5f));

  CHECK(ParsePreset(R"({"effect": {"type": "dither", "pattern": "blue-noise"}})", &p, &err));
  CHECK(p.effect == Effect::Dither && p.ditherPattern == DitherPattern::BlueNoise);
  CHECK(ParsePreset(R"({"effect": {"type": "dither", "pattern": "nonsense"}})", &p, &err));
  CHECK(p.ditherPattern == DitherPattern::Bayer);
}

static void TestPhaseBSimulations() {
  Preset p;
  std::string err;
  CHECK(ParsePreset("{}", &p, &err));
  CHECK(p.trail == 0.0f && Near(p.trailDecay, 1.2f));
  CHECK(ParsePreset(R"({"source": {"scene": "LIFE"}, "mouse": {"trail": 1.5, "trailDecay": 0}})", &p, &err));
  CHECK(p.scene == Scene::Life);
  CHECK(Near(p.trail, 1.5f));
  CHECK(Near(p.trailDecay, 0.1f));
  CHECK(ParsePreset(R"({"mouse": {"trail": 99, "trailDecay": 99}})", &p, &err));
  CHECK(p.trail == 3.0f && p.trailDecay == 10.0f);
}

static void TestPhaseCMedia() {
  Preset p;
  std::string err;
  CHECK(ParsePreset(R"({"source": {"type": "video", "path": "clip.mp4", "speed": 0.5}})", &p, &err));
  CHECK(p.sourceType == SourceType::Video && p.imagePath == "clip.mp4" && Near(p.speed, 0.5f));
  CHECK(ParsePreset(R"({"source": {"type": "video"}})", &p, &err));
  CHECK(p.sourceType == SourceType::Procedural);  // no path: fall back

  CHECK(Near(static_cast<float>(GifDelaySeconds(0)), 0.1f));
  CHECK(Near(static_cast<float>(GifDelaySeconds(1)), 0.1f));
  CHECK(Near(static_cast<float>(GifDelaySeconds(4)), 0.04f));

  std::vector<double> delays = {0.1, 0.2, 0.3};  // loop is 0.6 s
  CHECK(FrameAtTime(delays, 0.0) == 0);
  CHECK(FrameAtTime(delays, 0.099) == 0);
  CHECK(FrameAtTime(delays, 0.1) == 1);
  CHECK(FrameAtTime(delays, 0.35) == 2);
  CHECK(FrameAtTime(delays, 0.65) == 0);   // wrapped
  CHECK(FrameAtTime(delays, 600.25) == 1); // long-running
  CHECK(FrameAtTime(delays, -0.05) == 2);  // negative wraps backwards
  CHECK(FrameAtTime({}, 1.0) == 0);
  CHECK(FrameAtTime({0.0, 0.0}, 1.0) == 0);
}

static void TestPhaseDAppState() {
  AppState empty = ParseAppState("");
  CHECK(empty.preset.empty() && empty.mouse && empty.monitors.empty());
  CHECK(ParseAppState("not json").mouse);

  // v0.1 state files have no "monitors" and still load.
  AppState old = ParseAppState(R"({"preset": "02-amber-rain.glyph", "mouse": false})");
  CHECK(old.preset == "02-amber-rain.glyph" && !old.mouse && old.monitors.empty());

  AppState s;
  s.preset = "01-phosphor.glyph";
  s.mouse = false;
  s.monitors["\\\\.\\DISPLAY2"] = "06-crt \"terminal\".glyph";
  s.monitors["\\\\.\\DISPLAY3"] = "caf\xc3\xa9.glyph";
  AppState back = ParseAppState(SerializeAppState(s));
  CHECK(back.preset == s.preset);
  CHECK(back.mouse == false);
  CHECK(back.monitors == s.monitors);  // backslashes, quotes and UTF-8 survive the round trip

  std::vector<std::string> files = {"01-phosphor.glyph", "06-crt-terminal.glyph"};
  AppState pick;
  pick.preset = "01-PHOSPHOR.glyph";
  pick.monitors["B"] = "06-crt-terminal.glyph";
  pick.monitors["C"] = "deleted.glyph";
  CHECK(PresetForMonitor(pick, "A", files) == "01-phosphor.glyph");      // default, case-insensitive
  CHECK(PresetForMonitor(pick, "B", files) == "06-crt-terminal.glyph");  // its own choice
  CHECK(PresetForMonitor(pick, "C", files) == "01-phosphor.glyph");      // own choice gone: default
  pick.preset = "gone.glyph";
  CHECK(PresetForMonitor(pick, "A", files) == "01-phosphor.glyph");      // default gone: first file
  CHECK(PresetForMonitor(pick, "A", {}).empty());
}

static void TestBlueNoise() {
  const int size = 32;
  std::vector<uint16_t> ranks = MakeBlueNoise(size);
  CHECK(ranks.size() == static_cast<size_t>(size * size));
  // Every rank appears exactly once.
  std::vector<int> seen(size * size, 0);
  bool inRange = true;
  for (uint16_t r : ranks) {
    if (r >= size * size) inRange = false;
    else ++seen[r];
  }
  CHECK(inRange);
  bool permutation = true;
  for (int s : seen) permutation = permutation && s == 1;
  CHECK(permutation);
  CHECK(MakeBlueNoise(size) == ranks);  // deterministic

  // Blue noise has little low-frequency energy: thresholding at 50% should leave every 4x4 block close to
  // half full, where white noise would often stray far from it.
  int worst = 0;
  for (int by = 0; by < size; by += 4) {
    for (int bx = 0; bx < size; bx += 4) {
      int on = 0;
      for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) on += ranks[(by + y) * size + bx + x] < size * size / 2 ? 1 : 0;
      worst = std::max(worst, std::abs(on - 8));
    }
  }
  std::printf("  blue noise: worst 4x4 block is %d away from half\n", worst);
  CHECK(worst <= 3);
}

static bool SamePalette(const std::vector<Rgb>& a, const std::vector<Rgb>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (HexColor(a[i]) != HexColor(b[i])) return false;
  }
  return true;
}

static bool SamePreset(const Preset& a, const Preset& b) {
  return SamePalette(a.palette, b.palette) && Near(a.saturation, b.saturation) &&
         Near(a.cellBackground, b.cellBackground) && Near(a.edges, b.edges) && Near(a.blend, b.blend) &&
         a.name == b.name && a.sourceType == b.sourceType && a.scene == b.scene && a.imagePath == b.imagePath &&
         Near(a.speed, b.speed) && a.effect == b.effect && a.charset == b.charset && a.font == b.font &&
         Near(a.cellSize, b.cellSize) && Near(a.pixelScale, b.pixelScale) && a.ditherPattern == b.ditherPattern &&
         Near(a.dotSize, b.dotSize) && Near(a.angle, b.angle) && Near(a.brightness, b.brightness) &&
         Near(a.contrast, b.contrast) && Near(a.gamma, b.gamma) && a.invert == b.invert &&
         a.colorMode == b.colorMode && HexColor(a.foreground) == HexColor(b.foreground) &&
         HexColor(a.background) == HexColor(b.background) && Near(a.grain, b.grain) &&
         Near(a.scanlines, b.scanlines) && Near(a.vignette, b.vignette) && Near(a.bloom, b.bloom) &&
         Near(a.bloomThreshold, b.bloomThreshold) && Near(a.curvature, b.curvature) &&
         Near(a.chromatic, b.chromatic) && Near(a.mask, b.mask) && a.mouseMode == b.mouseMode &&
         Near(a.mouseRadius, b.mouseRadius) && Near(a.mouseStrength, b.mouseStrength) && a.ripples == b.ripples &&
         Near(a.rippleSpeed, b.rippleSpeed) && Near(a.spotlight, b.spotlight) && Near(a.glow, b.glow) &&
         Near(a.trail, b.trail) && Near(a.trailDecay, b.trailDecay) && a.fps == b.fps && a.idleFps == b.idleFps;
}

static bool RoundTrips(const Preset& p) {
  Preset back;
  std::string err;
  return ParsePreset(SerializePreset(p), &back, &err) && SamePreset(p, back);
}

static void TestPhaseESerializer() {
  CHECK(HexColor(Rgb{1.0f, 0.0f, 0.5f}) == "#ff0080");
  CHECK(HexColor(Rgb{2.0f, -1.0f, 0.0f}) == "#ff0000");  // clamped
  CHECK(RoundTrips(Preset{}));

  // Every enum value and awkward strings survive.
  Preset p;
  p.name = "Quotes \" back\\slash \xC3\xA9 tab\t";
  p.charset = " .\"\\@";
  p.font = "Cascadia Mono";
  p.sourceType = SourceType::Video;
  p.imagePath = "C:\\Videos\\loop.mp4";
  p.scene = Scene::Life;
  p.effect = Effect::Halftone;
  p.ditherPattern = DitherPattern::BlueNoise;
  p.colorMode = ColorMode::Source;
  p.mouseMode = MouseMode::None;
  p.invert = true;
  p.ripples = false;
  p.angle = -22.5f;
  p.brightness = -0.35f;
  p.speed = 0.0f;
  p.foreground = Rgb{0x12 / 255.0f, 0xab / 255.0f, 0xef / 255.0f};
  p.trail = 1.25f;
  p.fps = 144;
  p.idleFps = 5;
  CHECK(RoundTrips(p));
  for (MouseMode m : {MouseMode::Repel, MouseMode::Attract, MouseMode::Vortex}) {
    p.mouseMode = m;
    CHECK(RoundTrips(p));
  }
  for (Scene s : {Scene::Flow, Scene::Plasma, Scene::Rain}) {
    p.scene = s;
    p.sourceType = SourceType::Procedural;
    p.effect = Effect::Dither;
    CHECK(RoundTrips(p));
  }
  p.sourceType = SourceType::Image;
  CHECK(RoundTrips(p));

  // Numbers are written tidily.
  std::string text = SerializePreset(Preset{});
  CHECK(text.find("\"cellSize\": 14,") != std::string::npos);
  CHECK(text.find("\"contrast\": 1.1,") != std::string::npos);
  CHECK(text.find("\"path\"") == std::string::npos);  // no path for procedural presets without one
}

static void TestPhaseFColour() {
  Preset p;
  std::string err;
  // Defaults: single colour, the built-in gradient, nothing extra.
  CHECK(p.colorMode == ColorMode::Mono);
  CHECK(p.palette.size() == 5);
  CHECK(Near(p.saturation, 1.0f) && Near(p.cellBackground, 0.0f) && Near(p.edges, 0.0f) && Near(p.blend, 0.0f));

  // Mode names, including the spellings people are likely to type.
  const char* grays[] = {"grayscale", "greyscale", "gray", "Grey"};
  for (const char* name : grays) {
    CHECK(ParsePreset(std::string(R"({"color": {"mode": ")") + name + R"("}})", &p, &err));
    CHECK(p.colorMode == ColorMode::Grayscale);
  }
  const char* gradients[] = {"gradient", "palette", "multicolor", "multicolour"};
  for (const char* name : gradients) {
    CHECK(ParsePreset(std::string(R"({"color": {"mode": ")") + name + R"("}})", &p, &err));
    CHECK(p.colorMode == ColorMode::Gradient);
  }
  CHECK(ParsePreset(R"({"color": {"mode": "colour"}})", &p, &err) && p.colorMode == ColorMode::Source);

  // Palettes: hex strings, bad entries skipped, at most eight, at least two.
  CHECK(ParsePreset(R"({"color": {"mode": "gradient", "palette": ["#000", "nope", 3, "#ff0000", "#fff"]}})", &p, &err));
  CHECK(p.palette.size() == 3);
  CHECK(HexColor(p.palette[1]) == "#ff0000");
  CHECK(ParsePreset(R"({"color": {"palette": ["#000"]}})", &p, &err));
  CHECK(p.palette.size() == 5);  // one colour is not a gradient: keep the default
  CHECK(ParsePreset(R"({"color": {"palette": ["#000","#111","#222","#333","#444","#555","#666","#777","#888","#999"]}})",
                    &p, &err));
  CHECK(p.palette.size() == 8);
  CHECK(HexColor(p.palette[7]) == "#777777");

  // Clamping.
  CHECK(ParsePreset(R"({"color": {"saturation": 9, "cellBackground": -1},
                        "effect": {"edges": 2, "blend": -0.5}})", &p, &err));
  CHECK(Near(p.saturation, 2.0f) && Near(p.cellBackground, 0.0f) && Near(p.edges, 1.0f) && Near(p.blend, 0.0f));

  // Round trip through the writer.
  Preset q;
  q.colorMode = ColorMode::Gradient;
  q.palette = {Rgb{0, 0, 0}, Rgb{1, 0, 0}, Rgb{1, 1, 0}, Rgb{1, 1, 1}};
  q.saturation = 1.4f;
  q.cellBackground = 0.6f;
  q.edges = 0.35f;
  q.blend = 0.25f;
  CHECK(RoundTrips(q));
  q.colorMode = ColorMode::Grayscale;
  CHECK(RoundTrips(q));
  CHECK(SerializePreset(q).find(R"("palette": ["#000000", "#ff0000", "#ffff00", "#ffffff"])") != std::string::npos);
}

static void TestBundledPresets(const std::filesystem::path& dir) {
  int count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    std::string name = entry.path().filename().string();
    bool isPreset = entry.path().extension() == ".glyph" || name.size() > 14 &&
                    name.compare(name.size() - 14, 14, ".glyph.example") == 0;
    if (!isPreset) continue;
    std::ifstream file(entry.path(), std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    Preset p;
    std::string err;
    bool ok = ParsePreset(text.str(), &p, &err);
    if (!ok) std::printf("  %s: %s\n", name.c_str(), err.c_str());
    CHECK(ok);
    CHECK(p.name != "Untitled");
    CHECK(RoundTrips(p));  // the settings window can save every bundled look unchanged
    ++count;
  }
  CHECK(count >= 4);
  std::printf("  checked %d bundled presets\n", count);
}

int main(int argc, char** argv) {
  TestJsonBasics();
  TestJsonCommentsAndTrailingCommas();
  TestJsonUnicode();
  TestJsonErrors();
  TestHexColor();
  TestPresetDefaultsAndClamping();
  TestPhaseAEffects();
  TestBlueNoise();
  TestPhaseBSimulations();
  TestPhaseCMedia();
  TestPhaseDAppState();
  TestPhaseESerializer();
  TestPhaseFColour();
  TestBundledPresets(argc > 1 ? argv[1] : "presets");
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
