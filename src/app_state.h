#pragma once
// %APPDATA%\Glyphwall\state.json: which preset each monitor shows, and the mouse toggle. Portable C++ so it
// can be unit-tested. Strings are UTF-8.
#include <map>
#include <string>
#include <vector>

namespace glyphwall {

struct AppState {
  std::string preset;                           // preset file for every monitor without its own choice
  std::map<std::string, std::string> monitors;  // monitor device name (e.g. \\.\DISPLAY2) -> preset file
  bool mouse = true;
  bool glass = false;                           // settings window on a frosted-glass backdrop
};

// Missing or malformed state gives the defaults.
AppState ParseAppState(const std::string& jsonText);
std::string SerializeAppState(const AppState& state);

// The preset file a monitor should show: its own choice if that file still exists, else the default if it
// exists, else the first available file. Empty when there are no presets. Names compare case-insensitively
// (ASCII), as Windows file names do.
std::string PresetForMonitor(const AppState& state, const std::string& device,
                             const std::vector<std::string>& available);

}  // namespace glyphwall
