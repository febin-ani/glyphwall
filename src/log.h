#pragma once
#include <string>

namespace glyphwall {

// Appends a timestamped line to %APPDATA%\Glyphwall\glyphwall.log and the debugger output.
void Log(const std::wstring& message);
void LogHr(const wchar_t* what, long hr);

}  // namespace glyphwall
