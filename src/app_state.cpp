#include "app_state.h"

#include <cctype>

#include "json.h"

namespace glyphwall {

namespace {

bool SameName(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

const std::string* Find(const std::vector<std::string>& available, const std::string& name) {
  if (name.empty()) return nullptr;
  for (const std::string& file : available) {
    if (SameName(file, name)) return &file;
  }
  return nullptr;
}

}  // namespace

AppState ParseAppState(const std::string& jsonText) {
  AppState state;
  json::Value root;
  std::string error;
  if (!json::Parse(jsonText, &root, &error) || !root.IsObject()) return state;
  state.preset = root["preset"].AsString("");
  state.mouse = root["mouse"].AsBool(true);
  state.glass = root["glass"].AsBool(false);
  const json::Value& monitors = root["monitors"];
  if (monitors.IsObject()) {
    for (const auto& [device, file] : monitors.object) {
      if (file.type == json::Value::Type::String && !file.string.empty()) state.monitors[device] = file.string;
    }
  }
  return state;
}

std::string SerializeAppState(const AppState& state) {
  std::string out = "{\n  \"preset\": " + json::Quote(state.preset) + ",\n";
  out += "  \"mouse\": " + std::string(state.mouse ? "true" : "false") + ",\n";
  out += "  \"glass\": " + std::string(state.glass ? "true" : "false");
  if (!state.monitors.empty()) {
    out += ",\n  \"monitors\": {";
    bool first = true;
    for (const auto& [device, file] : state.monitors) {
      out += first ? "\n" : ",\n";
      out += "    " + json::Quote(device) + ": " + json::Quote(file);
      first = false;
    }
    out += "\n  }";
  }
  return out + "\n}\n";
}

std::string PresetForMonitor(const AppState& state, const std::string& device,
                             const std::vector<std::string>& available) {
  auto own = state.monitors.find(device);
  if (own != state.monitors.end()) {
    if (const std::string* file = Find(available, own->second)) return *file;
  }
  if (const std::string* file = Find(available, state.preset)) return *file;
  return available.empty() ? std::string() : available.front();
}

}  // namespace glyphwall
