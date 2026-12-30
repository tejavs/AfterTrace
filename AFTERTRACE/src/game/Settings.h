#pragma once
// Player preferences from the Settings menu (saved in %LOCALAPPDATA%\AFTERTRACE\user.cfg): mouse and view,
// display, audio volumes and key bindings. Gameplay balance stays in assets/config/tuning.cfg.
#include "core/Config.h"

#include <array>
#include <ostream>
#include <string>

namespace at {

enum class Action : int {
    Forward, Back, Left, Right, Jump, Fire, Weapon1, Weapon2, SwapWeapon, Scan, Clone, Grenade, Scoreboard, Count
};
constexpr int kActionCount = static_cast<int>(Action::Count);
const char* actionName(Action a);    // "Move forward", ...
const char* actionKey(Action a);     // user.cfg key suffix: "forward", ...
std::string keyName(int vk);         // "W", "Space", "Left mouse", ...
bool bindableKey(int vk);            // Esc and the F3 / F5 / F12 tool keys are reserved

struct GameSettings {
    // Mouse and view
    float sensitivity = 1.0f;  // multiplier on tuning.cfg input.mouse_sensitivity
    bool invertY = false;
    float fov = 90.0f;         // horizontal degrees
    // Display
    bool fullscreen = false;   // borderless window covering the monitor
    int windowW = 1600, windowH = 900;
    bool vsync = true;
    float uiScale = 1.0f;      // multiplier on the monitor's DPI scale
    // Audio (used once sound arrives in M9)
    float masterVolume = 0.8f;
    float effectsVolume = 1.0f;
    // Keys (Windows virtual-key codes; mouse buttons are VK_LBUTTON / VK_RBUTTON / VK_MBUTTON / VK_XBUTTON1/2)
    std::array<int, kActionCount> keys{};

    static std::array<int, kActionCount> defaultKeys();
    // tuning: render.* defaults; user: saved choices (missing keys keep the defaults)
    void load(const Config& user, const Config& tuning);
    void save(std::ostream& out) const;
    int key(Action a) const { return keys[static_cast<size_t>(a)]; }
    // Binds `vk` to `a`; an action that had `vk` gets `a`'s old key (a swap, so nothing is left unbound).
    void bind(Action a, int vk);
};

} // namespace at
