#include <windows.h>
#include <objbase.h>

#include <cwchar>

#include "app.h"
#include "tray.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // One wallpaper engine per user session.
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Glyphwall.SingleInstance");
  bool openSettings = commandLine && std::wcsstr(commandLine, L"--settings") != nullptr;
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex);
    // Already running: `--settings` opens the settings window there.
    if (openSettings) {
      if (HWND running = FindWindowW(glyphwall::kControlClass, nullptr)) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(running, glyphwall::kOpenSettingsMessage, 0, 0);
      }
    }
    return 0;
  }

  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
  int code = 1;
  {
    glyphwall::App app;
    if (app.Init(instance, openSettings)) code = app.Run();
  }
  CoUninitialize();
  if (mutex) CloseHandle(mutex);
  return code;
}
