#include "power_monitor.h"

#include <shellapi.h>

#include <cwchar>

namespace glyphwall {

namespace {

bool IsShellWindow(HWND hwnd) {
  wchar_t cls[64] = {};
  GetClassNameW(hwnd, cls, 64);
  return wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
         wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

// True when the foreground window covers its whole monitor (borderless games, video players, F11 browsers).
bool ForegroundCoversMonitor() {
  HWND fg = GetForegroundWindow();
  if (!fg || IsShellWindow(GetAncestor(fg, GA_ROOT))) return false;
  if (!IsWindowVisible(fg) || IsIconic(fg)) return false;
  RECT window;
  if (!GetWindowRect(fg, &window)) return false;
  MONITORINFO mi{sizeof(mi)};
  if (!GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  return window.left <= mi.rcMonitor.left && window.top <= mi.rcMonitor.top &&
         window.right >= mi.rcMonitor.right && window.bottom >= mi.rcMonitor.bottom;
}

}  // namespace

PowerState PowerMonitor::Poll() const {
  PowerState state;

  SYSTEM_POWER_STATUS power{};
  if (GetSystemPowerStatus(&power)) {
    state.onBattery = power.ACLineStatus == 0;
    if (power.SystemStatusFlag == 1) {
      state.pause = true;
      state.reason = L"battery saver is on";
      return state;
    }
  }

  if (locked_) {
    state.pause = true;
    state.reason = L"the session is locked";
    return state;
  }

  if (GetSystemMetrics(SM_REMOTESESSION)) {
    state.pause = true;
    state.reason = L"this is a remote desktop session";
    return state;
  }

  QUERY_USER_NOTIFICATION_STATE notification{};
  if (SUCCEEDED(SHQueryUserNotificationState(&notification))) {
    // QUNS_BUSY is deliberately not checked: Windows reports it for any topmost window that covers the
    // monitor, including transparent overlays (screen pens, recorders, assistant apps), which would keep the
    // wallpaper paused forever. Real borderless fullscreen apps are caught by ForegroundCoversMonitor below.
    if (notification == QUNS_RUNNING_D3D_FULL_SCREEN || notification == QUNS_PRESENTATION_MODE) {
      state.pause = true;
      state.reason = L"a fullscreen app is running";
      return state;
    }
  }

  if (ForegroundCoversMonitor()) {
    state.pause = true;
    state.reason = L"a fullscreen window covers the desktop";
  }
  return state;
}

}  // namespace glyphwall
