#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace glyphwall {

std::wstring ExeDir();   // folder that holds glyphwall.exe
std::wstring DataDir();  // %APPDATA%\Glyphwall, created on first use
std::wstring PresetDir();  // %APPDATA%\Glyphwall\presets

std::string ToUtf8(const std::wstring& text);
std::wstring FromUtf8(const std::string& text);

bool ReadFileBytes(const std::wstring& path, std::string* out);
bool WriteFileBytes(const std::wstring& path, const std::string& data);
bool FileExists(const std::wstring& path);
uint64_t LastWriteTime(const std::wstring& path);  // 0 when missing

// Sorted file names (not full paths) in `dir` that match `pattern`, e.g. L"*.glyph".
std::vector<std::wstring> ListFiles(const std::wstring& dir, const std::wstring& pattern);

// Resolves `path` against `baseDir` unless it is already absolute.
std::wstring ResolvePath(const std::wstring& baseDir, const std::wstring& path);

}  // namespace glyphwall
