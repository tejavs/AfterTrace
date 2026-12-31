#pragma once
#include <filesystem>
#include <string>

namespace at {

// The game builds paths with backslashes; this opens them on every platform.
std::filesystem::path filePath(const std::wstring& path);

// Folder containing AFTERTRACE.exe, with a trailing backslash.
std::wstring exeDir();

// The game's name as players see it (menus and the window title).
inline constexpr wchar_t kGameTitle[] = L"Aftertrace: Echoes of the Unseen";

// Where settings, logs and screenshots go: %LOCALAPPDATA%\AFTERTRACE\ (created if needed), so the game also works
// from a folder it may not write to. Falls back to the exe's folder.
std::wstring userDir();

// Call after writing in userDir(): the browser version copies it to the browser's storage.
void keepUserFiles();

} // namespace at
