#include "platform/Input.h"

namespace at {

void Input::onKey(UINT vk, bool down) {
    if (vk >= 256) return;
    if (down && !down_[vk]) pressed_[vk] = true;
    down_[vk] = down;
}

void Input::onRawMouse(long dx, long dy) {
    if (!captured_) return;
    dx_ += static_cast<float>(dx);
    dy_ += static_cast<float>(dy);
}

void Input::releaseAll() {
    down_.fill(false);
    pressed_.fill(false);
    dx_ = dy_ = wheel_ = 0;
}

void Input::endFrame() {
    pressed_.fill(false);
    dx_ = dy_ = wheel_ = 0;
}

void Input::reclip(HWND hwnd) {
    if (!captured_) return;
    RECT r;
    GetClientRect(hwnd, &r);
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
    ClipCursor(&r);
}

void Input::setCaptured(HWND hwnd, bool captured) {
    if (captured == captured_) return;
    captured_ = captured;
    if (captured) {
        reclip(hwnd);
        ShowCursor(FALSE);
    } else {
        ClipCursor(nullptr);
        ShowCursor(TRUE);
    }
    dx_ = dy_ = 0;
}

} // namespace at
