#include <windows.h>
#include <objbase.h>

#include "app.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // One wallpaper engine per user session.
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Glyphwall.SingleInstance");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex);
    return 0;
  }

  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
  int code = 1;
  {
    glyphwall::App app;
    if (app.Init(instance)) code = app.Run();
  }
  CoUninitialize();
  if (mutex) CloseHandle(mutex);
  return code;
}
