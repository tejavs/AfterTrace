#pragma once
#include <string>

namespace at {

// Writes to aftertrace.log next to the exe and to the debugger output.
void logInit(const std::wstring& path);
void logf(const char* fmt, ...);

} // namespace at
