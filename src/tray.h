#pragma once
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

namespace glyphwall {

constexpr UINT kTrayMessage = WM_APP + 1;

enum TrayCommand : UINT {
  kCmdPause = 100,
  kCmdNextPreset,
  kCmdEditPreset,
  kCmdOpenPresets,
  kCmdToggleMouse,
  kCmdStartup,
  kCmdOpenLog,
  kCmdQuit,
  kCmdPresetFirst = 1000,  // kCmdPresetFirst + index selects that preset
};

struct TrayMenuState {
  bool paused = false;
  bool mouseEnabled = true;
  bool startWithWindows = false;
  std::vector<std::wstring> presets;
  int currentPreset = -1;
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
