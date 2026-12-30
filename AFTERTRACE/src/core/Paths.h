#pragma once
#include <string>

namespace at {

// Folder containing AFTERTRACE.exe, with a trailing backslash.
std::wstring exeDir();

// The game's name as players see it (menus and the window title).
inline constexpr wchar_t kGameTitle[] = L"Aftertrace: Echoes of the Unseen";

// Where settings, logs and screenshots go: %LOCALAPPDATA%\AFTERTRACE\ (created if needed), so the game also works
// from a folder it may not write to. Falls back to the exe's folder.
std::wstring userDir();

} // namespace at
