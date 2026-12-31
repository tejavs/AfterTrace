#pragma once
// The few Windows names the shared code uses, for the browser build (see web/PlatformWeb.cpp).
#include <cstdint>
#include <cstddef>
#include <cwchar>
#include <ctime>

typedef void* HWND;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef int BOOL;
typedef intptr_t LRESULT, LPARAM;
typedef uintptr_t WPARAM;
typedef long LONG;
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAPVK_VK_TO_VSC 0

inline bool SetWindowTextW(HWND, const wchar_t*) { return true; }
inline UINT MapVirtualKeyW(UINT, UINT) { return 0; }
inline int GetKeyNameTextW(LONG, wchar_t*, int) { return 0; }
DWORD GetTickCount();

enum {
    VK_LBUTTON = 1, VK_RBUTTON = 2, VK_MBUTTON = 4, VK_XBUTTON1 = 5, VK_XBUTTON2 = 6, VK_BACK = 8, VK_TAB = 9,
    VK_RETURN = 13, VK_SHIFT = 16, VK_CONTROL = 17, VK_MENU = 18, VK_CAPITAL = 20, VK_ESCAPE = 27, VK_SPACE = 32,
    VK_LEFT = 37, VK_UP = 38, VK_RIGHT = 39, VK_DOWN = 40, VK_DELETE = 46, VK_LWIN = 91, VK_RWIN = 92, VK_APPS = 93,
    VK_NUMPAD0 = 96, VK_NUMPAD9 = 105, VK_F1 = 112, VK_F3 = 114, VK_F5 = 116, VK_F12 = 123, VK_F24 = 135
};
