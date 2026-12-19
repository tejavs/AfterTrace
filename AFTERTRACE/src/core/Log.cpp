#include "core/Log.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace at {

static FILE* g_logFile = nullptr;
static std::mutex g_logMutex;

void logInit(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) fclose(g_logFile);
    g_logFile = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
}

void logf(const char* fmt, ...) {
    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[2100];
    snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d] %s\n",
             t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg);

    std::lock_guard<std::mutex> lock(g_logMutex);
    OutputDebugStringA(line);
    if (g_logFile) {
        fputs(line, g_logFile);
        fflush(g_logFile);
    }
}

} // namespace at
