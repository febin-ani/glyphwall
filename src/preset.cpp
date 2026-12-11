#include "preset.h"

#include <algorithm>
#include <cctype>

#include "json.h"

namespace glyphwall {

namespace {

float Clamp(double v, float lo, float hi) {
  return static_cast<float>(std::clamp(v, static_cast<double>(lo), static_cast<double>(hi)));
}

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

void ReadColor(const json::Value& v, Rgb* out) {
  Rgb parsed;
  if (v.type == json::Value::Type::String && ParseHexColor(v.string, &parsed)) *out = parsed;
}

}  // namespace

bool ParseHexColor(const std::string& text, Rgb* out) {
  std::string hex = text;
  if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
  if (hex.size() == 3) hex = {hex[0], hex[0], hex[1], hex[1], hex[2], hex[2]};
  if (hex.size() != 6) return false;
  unsigned value = 0;
  for (char c : hex) {
    value <<= 4;
    if (c >= '0' && c <= '9') value |= c - '0';
    else if (c >= 'a' && c <= 'f') value |= c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') value |= c - 'A' + 10;
    else return false;
  }
  out->r = ((value >> 16) & 0xFF) / 255.0f;
  out->g = ((value >> 8) & 0xFF) / 255.0f;
  out->b = (value & 0xFF) / 255.0f;
  return true;
}

bool ParsePreset(const std::string& jsonText, Preset* out, std::string* error) {
  json::Value root;
  if (!json::Parse(jsonText, &root, error)) return false;
  if (!root.IsObject()) {
    if (error) *error = "the preset must be a JSON object";
    return false;
  }

  Preset p;
  p.name = root["name"].AsString(p.name);

  const json::Value& source = root["source"];
  std::string type = Lower(source["type"].AsString("procedural"));
  p.sourceType = type == "image" ? SourceType::Image : type == "video" ? SourceType::Video : SourceType::Procedural;
  std::string scene = Lower(source["scene"].AsString("flow"));
  if (scene == "plasma") p.scene = Scene::Plasma;
  else if (scene == "rain") p.scene = Scene::Rain;
  else if (scene == "life") p.scene = Scene::Life;
  else p.scene = Scene::Flow;
  p.imagePath = source["path"].AsString("");
  p.speed = Clamp(source["speed"].AsNumber(p.speed), 0.0f, 10.0f);
  if (p.sourceType != SourceType::Procedural && p.imagePath.empty()) p.sourceType = SourceType::Procedural;

  const json::Value& effect = root["effect"];
  std::string effectType = Lower(effect["type"].AsString("ascii"));
  if (effectType == "dither") p.effect = Effect::Dither;
  else if (effectType == "halftone") p.effect = Effect::Halftone;
  else p.effect = Effect::Ascii;
  p.charset = effect["charset"].AsString(p.charset);
  if (p.charset.empty()) p.charset = " #";
  p.font = effect["font"].AsString(p.font);
  p.cellSize = Clamp(effect["cellSize"].AsNumber(p.cellSize), 4.0f, 64.0f);
  p.pixelScale = Clamp(effect["pixelScale"].AsNumber(p.pixelScale), 1.0f, 16.0f);
  std::string pattern = Lower(effect["pattern"].AsString("bayer"));
  p.ditherPattern = (pattern == "blue-noise" || pattern == "bluenoise" || pattern == "blue")
                        ? DitherPattern::BlueNoise
                        : DitherPattern::Bayer;
  p.dotSize = Clamp(effect["dotSize"].AsNumber(p.dotSize), 3.0f, 64.0f);
  p.angle = Clamp(effect["angle"].AsNumber(p.angle), -360.0f, 360.0f);

  const json::Value& adjust = root["adjust"];
  p.brightness = Clamp(adjust["brightness"].AsNumber(p.brightness), -1.0f, 1.0f);
  p.contrast = Clamp(adjust["contrast"].AsNumber(p.contrast), 0.0f, 4.0f);
  p.gamma = Clamp(adjust["gamma"].AsNumber(p.gamma), 0.1f, 4.0f);
  p.invert = adjust["invert"].AsBool(p.invert);

  const json::Value& color = root["color"];
  p.colorMode = Lower(color["mode"].AsString("mono")) == "source" ? ColorMode::Source : ColorMode::Mono;
  ReadColor(color["foreground"], &p.foreground);
  ReadColor(color["background"], &p.background);

  const json::Value& post = root["post"];
  p.grain = Clamp(post["grain"].AsNumber(p.grain), 0.0f, 1.0f);
  p.scanlines = Clamp(post["scanlines"].AsNumber(p.scanlines), 0.0f, 1.0f);
  p.vignette = Clamp(post["vignette"].AsNumber(p.vignette), 0.0f, 1.0f);
  p.bloom = Clamp(post["bloom"].AsNumber(p.bloom), 0.0f, 3.0f);
  p.bloomThreshold = Clamp(post["bloomThreshold"].AsNumber(p.bloomThreshold), 0.0f, 0.95f);
  p.curvature = Clamp(post["curvature"].AsNumber(p.curvature), 0.0f, 1.0f);
  p.chromatic = Clamp(post["chromatic"].AsNumber(p.chromatic), 0.0f, 1.0f);
  p.mask = Clamp(post["mask"].AsNumber(p.mask), 0.0f, 1.0f);

  const json::Value& mouse = root["mouse"];
  std::string mode = Lower(mouse["mode"].AsString("repel"));
  if (mode == "none" || mode == "off") p.mouseMode = MouseMode::None;
  else if (mode == "attract") p.mouseMode = MouseMode::Attract;
  else if (mode == "vortex") p.mouseMode = MouseMode::Vortex;
  else p.mouseMode = MouseMode::Repel;
  p.mouseRadius = Clamp(mouse["radius"].AsNumber(p.mouseRadius), 20.0f, 1200.0f);
  p.mouseStrength = Clamp(mouse["strength"].AsNumber(p.mouseStrength), 0.0f, 4.0f);
  p.ripples = mouse["ripples"].AsBool(p.ripples);
  p.rippleSpeed = Clamp(mouse["rippleSpeed"].AsNumber(p.rippleSpeed), 50.0f, 4000.0f);
  p.spotlight = Clamp(mouse["spotlight"].AsNumber(p.spotlight), 0.0f, 2.0f);
  p.glow = Clamp(mouse["glow"].AsNumber(p.glow), 0.0f, 2.0f);
  p.trail = Clamp(mouse["trail"].AsNumber(p.trail), 0.0f, 3.0f);
  p.trailDecay = Clamp(mouse["trailDecay"].AsNumber(p.trailDecay), 0.1f, 10.0f);

  p.fps = static_cast<int>(Clamp(root["fps"].AsNumber(p.fps), 5.0f, 240.0f));
  p.idleFps = static_cast<int>(Clamp(root["idleFps"].AsNumber(p.idleFps), 1.0f, 60.0f));
  p.idleFps = std::min(p.idleFps, p.fps);

  *out = std::move(p);
  return true;
}

}  // namespace glyphwall
