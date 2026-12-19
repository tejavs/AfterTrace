#pragma once
#include <windows.h>
#include <array>

namespace at {

// Keyboard + mouse state. Mouse movement comes from raw input (no acceleration, sub-pixel precise).
// Mouse buttons are stored in the same table as keys using VK_LBUTTON / VK_RBUTTON / VK_MBUTTON.
class Input {
public:
    void onKey(UINT vk, bool down);
    void onRawMouse(long dx, long dy);
    void onWheel(float notches) { wheel_ += notches; }
    void releaseAll();
    void endFrame();  // clears per-frame edges and deltas

    bool down(int vk) const { return vk >= 0 && vk < 256 && down_[vk]; }
    bool pressed(int vk) const { return vk >= 0 && vk < 256 && pressed_[vk]; }
    float mouseDX() const { return dx_; }
    float mouseDY() const { return dy_; }
    float wheel() const { return wheel_; }
    // The first key or mouse button pressed this frame (0 = none); used to rebind keys.
    int firstPressed() const {
        for (int vk = 1; vk < 256; ++vk)
            if (pressed_[static_cast<size_t>(vk)]) return vk;
        return 0;
    }

    // Captured = cursor hidden and confined to the window, mouse drives the camera.
    void setCaptured(HWND hwnd, bool captured);
    void reclip(HWND hwnd);
    bool captured() const { return captured_; }

private:
    std::array<bool, 256> down_{};
    std::array<bool, 256> pressed_{};
    float dx_ = 0, dy_ = 0, wheel_ = 0;
    bool captured_ = false;
};

} // namespace at
