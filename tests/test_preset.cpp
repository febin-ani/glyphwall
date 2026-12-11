// Portable unit tests for the JSON reader and preset parsing. Runs on Windows and Linux:
//   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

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
  TestBundledPresets(argc > 1 ? argv[1] : "presets");
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
