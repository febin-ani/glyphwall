#pragma once
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

namespace glyphwall {

constexpr UINT kTrayMessage = WM_APP + 1;
// Sent to the running instance by `glyphwall.exe --settings`.
constexpr UINT kOpenSettingsMessage = WM_APP + 2;
constexpr wchar_t kControlClass[] = L"Glyphwall.Control";

enum TrayCommand : UINT {
  kCmdPause = 100,
  kCmdNextPreset,
  kCmdEditPreset,
  kCmdOpenPresets,
  kCmdToggleMouse,
  kCmdStartup,
  kCmdOpenLog,
  kCmdQuit,
  kCmdSettings,
  kCmdPresetFirst = 1000,         // + preset index: that preset on every monitor
  kCmdMonitorPresetFirst = 2000,  // + monitor * kMaxMenuPresets + preset index: that preset on one monitor
};

constexpr UINT kMaxMenuPresets = 200;
constexpr UINT kMaxMenuMonitors = 16;

struct TrayMonitorMenu {
  std::wstring label;  // e.g. "Monitor 2 (2560x1440): Phosphor"
  int currentPreset = -1;
};

struct TrayMenuState {
  bool paused = false;
  bool mouseEnabled = true;
  bool startWithWindows = false;
  std::vector<std::wstring> presets;
  int currentPreset = -1;                 // checked under "Presets" when every monitor shows it
  std::vector<TrayMonitorMenu> monitors;  // only filled when there is more than one monitor
};

class Tray {
 public:
  bool Add(HWND owner);
  void Remove();
  void SetTooltip(const std::wstring& text);
  // Shows the menu at the cursor and returns the chosen command, or 0.
  UINT ShowMenu(const TrayMenuState& state);

 private:
  NOTIFYICONDATAW data_{};
  bool added_ = false;
};

}  // namespace glyphwall
