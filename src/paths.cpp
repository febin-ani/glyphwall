#include "paths.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>

namespace glyphwall {

std::wstring ExeDir() {
  wchar_t buffer[MAX_PATH * 2];
  DWORD len = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
  std::wstring path(buffer, len);
  size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

std::wstring DataDir() {
  static std::wstring cached;
  if (!cached.empty()) return cached;
  PWSTR appData = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) {
    cached = std::wstring(appData) + L"\\Glyphwall";
    CoTaskMemFree(appData);
  } else {
    cached = ExeDir() + L"\\data";
  }
  CreateDirectoryW(cached.c_str(), nullptr);
  return cached;
}

std::wstring PresetDir() {
  std::wstring dir = DataDir() + L"\\presets";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

std::string ToUtf8(const std::wstring& text) {
  if (text.empty()) return {};
  int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                 nullptr, nullptr);
  std::string out(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                      nullptr, nullptr);
  return out;
}

std::wstring FromUtf8(const std::string& text) {
  if (text.empty()) return {};
  int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring out(size, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
  return out;
}

bool ReadFileBytes(const std::wstring& path, std::string* out) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(file, &size) || size.QuadPart > (64ll << 20)) {
    CloseHandle(file);
    return false;
  }
  out->resize(static_cast<size_t>(size.QuadPart));
  DWORD read = 0;
  BOOL ok = out->empty() || ReadFile(file, out->data(), static_cast<DWORD>(out->size()), &read, nullptr);
  CloseHandle(file);
  return ok && read == out->size();
}

bool WriteFileBytes(const std::wstring& path, const std::string& data) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  BOOL ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
  CloseHandle(file);
  return ok && written == data.size();
}

bool FileExists(const std::wstring& path) {
  DWORD attrs = GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

uint64_t LastWriteTime(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
  return (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
         data.ftLastWriteTime.dwLowDateTime;
}

std::vector<std::wstring> ListFiles(const std::wstring& dir, const std::wstring& pattern) {
  std::vector<std::wstring> names;
  WIN32_FIND_DATAW find;
  HANDLE handle = FindFirstFileW((dir + L"\\" + pattern).c_str(), &find);
  if (handle == INVALID_HANDLE_VALUE) return names;
  do {
    if (!(find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.emplace_back(find.cFileName);
  } while (FindNextFileW(handle, &find));
  FindClose(handle);
  std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) < 0;
  });
  return names;
}

std::wstring ResolvePath(const std::wstring& baseDir, const std::wstring& path) {
  if (path.size() >= 2 && (path[1] == L':' || (path[0] == L'\\' && path[1] == L'\\'))) return path;
  return baseDir + L"\\" + path;
}

}  // namespace glyphwall
