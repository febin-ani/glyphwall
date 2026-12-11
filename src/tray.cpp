#include <windows.h>
#include <shellapi.h>

#include "tray.h"

#include <commctrl.h>

#include <cwchar>

namespace glyphwall {

bool Tray::Add(HWND owner) {
  Remove();
  data_ = {};
  data_.cbSize = sizeof(data_);
  data_.hWnd = owner;
  data_.uID = 1;
  data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  data_.uCallbackMessage = kTrayMessage;
  // The app's own icon at the tray's size, falling back to the generic one.
  HICON icon = nullptr;
  LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), LIM_SMALL, &icon);
  data_.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
  wcsncpy_s(data_.szTip, L"Glyphwall", _TRUNCATE);
  added_ = Shell_NotifyIconW(NIM_ADD, &data_) != FALSE;
  if (added_) {
    data_.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data_);
  }
  return added_;
}

void Tray::Remove() {
  if (added_) Shell_NotifyIconW(NIM_DELETE, &data_);
  added_ = false;
}

void Tray::SetTooltip(const std::wstring& text) {
  if (!added_) return;
  wcsncpy_s(data_.szTip, text.c_str(), _TRUNCATE);
  data_.uFlags = NIF_TIP;
  Shell_NotifyIconW(NIM_MODIFY, &data_);
}

namespace {

HMENU PresetMenu(const std::vector<std::wstring>& presets, int current, UINT firstCommand) {
  HMENU menu = CreatePopupMenu();
  for (size_t i = 0; i < presets.size() && i < kMaxMenuPresets; ++i) {
    UINT flags = MF_STRING | (static_cast<int>(i) == current ? MF_CHECKED : 0);
    AppendMenuW(menu, flags, firstCommand + i, presets[i].c_str());
  }
  if (presets.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"(no presets found)");
  return menu;
}

}  // namespace

UINT Tray::ShowMenu(const TrayMenuState& state) {
  HMENU presets = PresetMenu(state.presets, state.currentPreset, kCmdPresetFirst);
  bool several = state.monitors.size() > 1;

  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, kCmdSettings, L"Settings...");
  SetMenuDefaultItem(menu, kCmdSettings, FALSE);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdPause, state.paused ? L"Resume\tWin+Alt+W" : L"Pause\tWin+Alt+W");
  AppendMenuW(menu, MF_STRING, kCmdNextPreset, L"Next preset");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(presets),
              several ? L"Presets (all monitors)" : L"Presets");
  for (size_t m = 0; several && m < state.monitors.size() && m < kMaxMenuMonitors; ++m) {
    HMENU sub = PresetMenu(state.presets, state.monitors[m].currentPreset,
                           kCmdMonitorPresetFirst + static_cast<UINT>(m) * kMaxMenuPresets);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), state.monitors[m].label.c_str());
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdEditPreset, L"Edit current preset...");
  AppendMenuW(menu, MF_STRING, kCmdOpenPresets, L"Open presets folder");
  AppendMenuW(menu, MF_STRING | (state.mouseEnabled ? MF_CHECKED : 0), kCmdToggleMouse,
              L"React to mouse");
  AppendMenuW(menu, MF_STRING | (state.startWithWindows ? MF_CHECKED : 0), kCmdStartup,
              L"Start with Windows");
  AppendMenuW(menu, MF_STRING, kCmdOpenLog, L"Open log");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kCmdQuit, L"Quit");

  POINT pt;
  GetCursorPos(&pt);
  // Required so the menu closes when the user clicks elsewhere.
  SetForegroundWindow(data_.hWnd);
  UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0,
                            data_.hWnd, nullptr);
  PostMessageW(data_.hWnd, WM_NULL, 0, 0);
  DestroyMenu(menu);  // also destroys the submenus
  return cmd;
}

}  // namespace glyphwall
