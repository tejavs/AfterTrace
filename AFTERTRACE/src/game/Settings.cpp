#include "game/Settings.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace at {

namespace {
struct ActionInfo {
    const char* name;
    const char* key;
    int defaultVk;
};
const ActionInfo kActions[kActionCount] = {
    {"Move forward", "forward", 'W'},     {"Move back", "back", 'S'},
    {"Move left", "left", 'A'},           {"Move right", "right", 'D'},
    {"Jump", "jump", VK_SPACE},           {"Fire", "fire", VK_LBUTTON},
    {"Weapon 1", "weapon1", '1'},         {"Weapon 2", "weapon2", '2'},
    {"Swap weapon", "swap", 'Q'},         {"Pulse Scan", "scan", 'E'},
    {"Phantom Clone", "clone", 'F'},      {"Throw Snare Grenade", "grenade", 'G'},
    {"Scoreboard (hold)", "scoreboard", VK_TAB},
};
} // namespace

const char* actionName(Action a) { return kActions[static_cast<int>(a)].name; }
const char* actionKey(Action a) { return kActions[static_cast<int>(a)].key; }

bool bindableKey(int vk) {
    return vk > 0 && vk < 256 && vk != VK_ESCAPE && vk != VK_F3 && vk != VK_F5 && vk != VK_F12 && vk != VK_LWIN &&
           vk != VK_RWIN && vk != VK_APPS;
}

std::string keyName(int vk) {
    switch (vk) {
    case VK_LBUTTON: return "Left mouse";
    case VK_RBUTTON: return "Right mouse";
    case VK_MBUTTON: return "Middle mouse";
    case VK_XBUTTON1: return "Mouse 4";
    case VK_XBUTTON2: return "Mouse 5";
    case VK_SPACE: return "Space";
    case VK_TAB: return "Tab";
    case VK_SHIFT: return "Shift";
    case VK_CONTROL: return "Ctrl";
    case VK_MENU: return "Alt";
    case VK_CAPITAL: return "Caps Lock";
    case VK_RETURN: return "Enter";
    case VK_BACK: return "Backspace";
    case VK_UP: return "Up";
    case VK_DOWN: return "Down";
    case VK_LEFT: return "Left";
    case VK_RIGHT: return "Right";
    case 0: return "(none)";
    default: break;
    }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);
    // Everything else: ask Windows for the key's printed name.
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    wchar_t wname[64] = {};
    if (scan && GetKeyNameTextW(static_cast<LONG>(scan << 16), wname, 64) > 0) {
        std::string out;
        for (const wchar_t* c = wname; *c; ++c) out.push_back(*c < 128 ? static_cast<char>(*c) : '?');
        return out;
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "Key %d", vk);
    return buf;
}

std::array<int, kActionCount> GameSettings::defaultKeys() {
    std::array<int, kActionCount> k{};
    for (int i = 0; i < kActionCount; ++i) k[static_cast<size_t>(i)] = kActions[i].defaultVk;
    return k;
}

void GameSettings::load(const Config& user, const Config& tuning) {
    sensitivity = std::clamp(user.getFloat("mouse.sensitivity", 1.0f), 0.1f, 5.0f);
    invertY = user.getInt("mouse.invert_y", 0) != 0;
    fov = std::clamp(user.getFloat("view.fov", tuning.getFloat("render.fov", 90.0f)), 70.0f, 120.0f);
    fullscreen = user.getInt("display.fullscreen", 0) != 0;
    windowW = std::clamp(user.getInt("display.width", tuning.getInt("render.width", 1600)), 800, 7680);
    windowH = std::clamp(user.getInt("display.height", tuning.getInt("render.height", 900)), 600, 4320);
    vsync = user.getInt("display.vsync", tuning.getBool("render.vsync", true) ? 1 : 0) != 0;
    uiScale = std::clamp(user.getFloat("display.ui_scale", 1.0f), 0.75f, 1.5f);
    masterVolume = std::clamp(user.getFloat("audio.master", 0.8f), 0.0f, 1.0f);
    effectsVolume = std::clamp(user.getFloat("audio.effects", 1.0f), 0.0f, 1.0f);
    keys = defaultKeys();
    for (int i = 0; i < kActionCount; ++i) {
        const int vk = user.getInt((std::string("key.") + kActions[i].key).c_str(), keys[static_cast<size_t>(i)]);
        if (bindableKey(vk)) keys[static_cast<size_t>(i)] = vk;
    }
}

void GameSettings::save(std::ostream& out) const {
    out << "mouse.sensitivity = " << sensitivity << "\n";
    out << "mouse.invert_y = " << (invertY ? 1 : 0) << "\n";
    out << "view.fov = " << fov << "\n";
    out << "display.fullscreen = " << (fullscreen ? 1 : 0) << "\n";
    out << "display.width = " << windowW << "\n";
    out << "display.height = " << windowH << "\n";
    out << "display.vsync = " << (vsync ? 1 : 0) << "\n";
    out << "display.ui_scale = " << uiScale << "\n";
    out << "audio.master = " << masterVolume << "\n";
    out << "audio.effects = " << effectsVolume << "\n";
    for (int i = 0; i < kActionCount; ++i)
        out << "key." << kActions[i].key << " = " << keys[static_cast<size_t>(i)] << "   # " << keyName(keys[static_cast<size_t>(i)])
            << "\n";
}

void GameSettings::bind(Action a, int vk) {
    if (!bindableKey(vk)) return;
    const size_t ai = static_cast<size_t>(a);
    for (size_t i = 0; i < keys.size(); ++i)
        if (i != ai && keys[i] == vk) keys[i] = keys[ai];
    keys[ai] = vk;
}

} // namespace at
