#include "core/Paths.h"

#include <windows.h>
#include <shlobj.h>
#include <iterator>

namespace at {

std::filesystem::path filePath(const std::wstring& path) { return path; }

std::wstring exeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring path(buf, len);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L".\\" : path.substr(0, slash + 1);
}

void keepUserFiles() {}

std::wstring userDir() {
    PWSTR local = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &local))) dir = local;
    CoTaskMemFree(local);
    if (dir.empty()) return exeDir();
    dir += L"\\AFTERTRACE";
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return exeDir();
    return dir + L"\\";
}

} // namespace at
