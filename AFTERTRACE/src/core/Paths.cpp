#include "core/Paths.h"

#include <windows.h>
#include <iterator>

namespace at {

std::wstring exeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring path(buf, len);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L".\\" : path.substr(0, slash + 1);
}

} // namespace at
