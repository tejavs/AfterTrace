#include "platform/Window.h"
#include "platform/Input.h"

#include <windowsx.h>

#include <algorithm>

namespace at {

static const wchar_t* kWindowClass = L"AftertraceWindow";

bool Window::create(const wchar_t* title, int width, int height, Input* input) {
    input_ = input;
    HINSTANCE inst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::wndProcStatic;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc)) return false;

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT r{0, 0, width, height};
    AdjustWindowRect(&r, style, FALSE);
    hwnd_ = CreateWindowExW(0, kWindowClass, title, style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, this);
    if (!hwnd_) return false;

    // Raw mouse input: unaccelerated deltas for aiming.
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.hwndTarget = hwnd_;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    ShowWindow(hwnd_, SW_SHOW);
    RECT cr;
    GetClientRect(hwnd_, &cr);
    width_ = cr.right;
    height_ = cr.bottom;
    return true;
}

void Window::setDisplayMode(bool fullscreen, int w, int h) {
    if (!hwnd_) return;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    fullscreen_ = fullscreen;
    if (fullscreen) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        const RECT& r = mi.rcMonitor;
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        const DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style);
        RECT r{0, 0, w, h};
        AdjustWindowRect(&r, style, FALSE);
        const RECT& work = mi.rcWork;
        const int ww = std::min<int>(r.right - r.left, work.right - work.left);
        const int wh = std::min<int>(r.bottom - r.top, work.bottom - work.top);
        SetWindowPos(hwnd_, HWND_NOTOPMOST, work.left + ((work.right - work.left) - ww) / 2,
                     work.top + ((work.bottom - work.top) - wh) / 2, ww, wh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
    if (input_) input_->reclip(hwnd_);
}

void Window::destroy() {
    if (hwnd_) {
        if (input_) input_->setCaptured(hwnd_, false);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr));
}

bool Window::pumpMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return !quit_;
}

LRESULT CALLBACK Window::wndProcStatic(HWND h, UINT m, WPARAM w, LPARAM l) {
    Window* self = nullptr;
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = h;
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    return self ? self->wndProc(h, m, w, l) : DefWindowProcW(h, m, w, l);
}

LRESULT Window::wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (hook_ && hook_(h, m, w, l)) return 1;
    switch (m) {
    case WM_CLOSE:
        quit_ = true;
        return 0;
    case WM_SIZE:
        minimized_ = (w == SIZE_MINIMIZED);
        if (!minimized_) {
            width_ = LOWORD(l);
            height_ = HIWORD(l);
            resized_ = true;
            input_->reclip(h);
        }
        return 0;
    case WM_ACTIVATE:
        focused_ = LOWORD(w) != WA_INACTIVE;
        if (!focused_) {
            input_->setCaptured(h, false);
            input_->releaseAll();
        }
        return 0;
    case WM_INPUT: {
        RAWINPUT raw;
        UINT size = sizeof(raw);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &raw, &size,
                            sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1) &&
            raw.header.dwType == RIM_TYPEMOUSE &&
            !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            input_->onRawMouse(raw.data.mouse.lLastX, raw.data.mouse.lLastY);
        }
        break;  // DefWindowProc must still see WM_INPUT
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (!(l & (1 << 30))) input_->onKey(static_cast<UINT>(w), true);  // ignore auto-repeat
        if (m == WM_SYSKEYDOWN) break;  // keep Alt+F4 working
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        input_->onKey(static_cast<UINT>(w), false);
        if (m == WM_SYSKEYUP) break;
        return 0;
    case WM_LBUTTONDOWN: input_->onKey(VK_LBUTTON, true); return 0;
    case WM_LBUTTONUP:   input_->onKey(VK_LBUTTON, false); return 0;
    case WM_RBUTTONDOWN: input_->onKey(VK_RBUTTON, true); return 0;
    case WM_RBUTTONUP:   input_->onKey(VK_RBUTTON, false); return 0;
    case WM_MBUTTONDOWN: input_->onKey(VK_MBUTTON, true); return 0;
    case WM_MBUTTONUP:   input_->onKey(VK_MBUTTON, false); return 0;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        input_->onKey(GET_XBUTTON_WPARAM(w) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2, m == WM_XBUTTONDOWN);
        return TRUE;
    case WM_MOUSEWHEEL:
        input_->onWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace at
