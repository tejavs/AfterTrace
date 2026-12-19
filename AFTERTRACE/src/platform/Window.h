#pragma once
#include <windows.h>
#include <functional>
#include <string>

namespace at {

class Input;

class Window {
public:
    bool create(const wchar_t* title, int width, int height, Input* input);
    void destroy();
    bool pumpMessages();  // returns false once the user closes the window

    HWND hwnd() const { return hwnd_; }
    int width() const { return width_; }
    int height() const { return height_; }
    bool minimized() const { return minimized_; }
    bool focused() const { return focused_; }
    bool consumeResized() { bool r = resized_; resized_ = false; return r; }
    void setTitle(const std::wstring& title) { SetWindowTextW(hwnd_, title.c_str()); }
    // Borderless fullscreen on the current monitor, or a normal window with a client area of w x h (centred).
    void setDisplayMode(bool fullscreen, int w, int h);
    bool fullscreen() const { return fullscreen_; }

    // Called first for every window message (used by the UI library). Return true if handled.
    using MessageHook = std::function<bool(HWND, UINT, WPARAM, LPARAM)>;
    void setMessageHook(MessageHook hook) { hook_ = std::move(hook); }

private:
    MessageHook hook_;
    static LRESULT CALLBACK wndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT wndProc(HWND, UINT, WPARAM, LPARAM);

    HWND hwnd_ = nullptr;
    Input* input_ = nullptr;
    int width_ = 0, height_ = 0;
    bool resized_ = false, minimized_ = false, focused_ = true, quit_ = false;
    bool fullscreen_ = false;
};

} // namespace at
