#include "log.h"

#include <windows.h>

#include <cstdio>
#include <mutex>

#include "paths.h"

namespace glyphwall {

namespace {
std::mutex g_logMutex;
}

void Log(const std::wstring& message) {
  SYSTEMTIME st;
  GetLocalTime(&st);
  wchar_t stamp[32];
  swprintf(stamp, 32, L"%04u-%02u-%02u %02u:%02u:%02u ", st.wYear, st.wMonth, st.wDay, st.wHour,
           st.wMinute, st.wSecond);
  std::wstring line = stamp + message + L"\r\n";
  OutputDebugStringW(line.c_str());

  std::lock_guard<std::mutex> lock(g_logMutex);
  std::wstring path = DataDir() + L"\\glyphwall.log";
  HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  std::string utf8 = ToUtf8(line);
  DWORD written = 0;
  WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
  CloseHandle(file);
}

void LogHr(const wchar_t* what, long hr) {
  wchar_t buffer[256];
  swprintf(buffer, 256, L"%ls failed: HRESULT 0x%08lX", what, static_cast<unsigned long>(hr));
  Log(buffer);
}

}  // namespace glyphwall
