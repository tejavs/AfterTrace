// Browser versions of core/Log, core/Paths, platform/Window and platform/Input.
#include "core/Log.h"
#include "core/Paths.h"
#include "platform/Input.h"
#include "platform/Window.h"
#include "web/PlatformWeb.h"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <map>
#include <string>

DWORD GetTickCount() { return static_cast<DWORD>(emscripten_get_now()); }

namespace at {

// ---------------------------------------------------------------- log and paths

void logInit(const std::wstring&) {}

void logf(const char* fmt, ...) {
    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    emscripten_console_log(msg);
}

std::filesystem::path filePath(const std::wstring& path) {
    std::string s;
    for (wchar_t c : path) s.push_back(c == L'\\' ? '/' : c < 128 ? static_cast<char>(c) : '_');
    return s;
}
std::wstring exeDir() { return L"/"; }
std::wstring userDir() { return L"/user/"; }

// Settings and progress live in the browser's local storage (which may be switched off: then they last one visit).
EM_JS(void, storeText, (const char* text), { try { localStorage.setItem('aftertrace', UTF8ToString(text)); } catch (e) {} });
EM_JS(char*, storedText, (), {
    let t = String();
    try { t = localStorage.getItem('aftertrace') || String(); } catch (e) {}
    const n = lengthBytesUTF8(t) + 1, p = _malloc(n);
    stringToUTF8(t, p, n);
    return p;
});
void keepUserFiles() {
    std::ifstream in("/user/user.cfg");
    std::stringstream s;
    s << in.rdbuf();
    storeText(s.str().c_str());
}
void loadUserFiles() {
    std::filesystem::create_directory("/user");
    char* t = storedText();
    if (*t) std::ofstream("/user/user.cfg") << t;
    std::free(t);
}

// ---------------------------------------------------------------- input

// Allowed for a few seconds after a click or key; otherwise "pointerlockerror" follows (see onLockError).
EM_JS(void, lockPointer, (), {
    const p = document.getElementById('canvas').requestPointerLock();
    if (p && p.catch) p.catch(() => {});
});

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
void Input::reclip(HWND) {}
void Input::setCaptured(HWND, bool captured) {
    if (captured == captured_) return;
    captured_ = captured;  // the browser is told once a frame (Window::pumpMessages), so off-and-on changes nothing
    dx_ = dy_ = 0;
}

namespace {

Input* g_input = nullptr;
float g_dpr = 1;
bool g_locked = false, g_asked = false;

struct Key {
    int vk;
    ImGuiKey ui;
};
// By position on the keyboard, so W A S D stay under the same fingers on every layout.
Key keyOf(const char* code) {
    if (!std::strncmp(code, "Key", 3) && code[3] && !code[4]) return {code[3], static_cast<ImGuiKey>(ImGuiKey_A + (code[3] - 'A'))};
    if (!std::strncmp(code, "Digit", 5)) return {code[5], static_cast<ImGuiKey>(ImGuiKey_0 + (code[5] - '0'))};
    if (!std::strncmp(code, "Numpad", 6) && code[6] >= '0' && code[6] <= '9') return {VK_NUMPAD0 + code[6] - '0', static_cast<ImGuiKey>(ImGuiKey_Keypad0 + (code[6] - '0'))};
    static const std::map<std::string, Key> named = {
        {"Space", {VK_SPACE, ImGuiKey_Space}}, {"Tab", {VK_TAB, ImGuiKey_Tab}}, {"Escape", {VK_ESCAPE, ImGuiKey_Escape}},
        {"Enter", {VK_RETURN, ImGuiKey_Enter}}, {"Backspace", {VK_BACK, ImGuiKey_Backspace}}, {"Delete", {VK_DELETE, ImGuiKey_Delete}},
        {"ShiftLeft", {VK_SHIFT, ImGuiKey_LeftShift}}, {"ShiftRight", {VK_SHIFT, ImGuiKey_RightShift}},
        {"ControlLeft", {VK_CONTROL, ImGuiKey_LeftCtrl}}, {"AltLeft", {VK_MENU, ImGuiKey_LeftAlt}},
        {"ArrowLeft", {VK_LEFT, ImGuiKey_LeftArrow}}, {"ArrowRight", {VK_RIGHT, ImGuiKey_RightArrow}},
        {"ArrowUp", {VK_UP, ImGuiKey_UpArrow}}, {"ArrowDown", {VK_DOWN, ImGuiKey_DownArrow}}};
    const auto it = named.find(code);
    return it == named.end() ? Key{0, ImGuiKey_None} : it->second;
}

EM_BOOL onKeyEvent(int type, const EmscriptenKeyboardEvent* e, void*) {
    const Key k = keyOf(e->code);
    const bool down = type == EMSCRIPTEN_EVENT_KEYDOWN;
    ImGuiIO& io = ImGui::GetIO();
    if (k.ui != ImGuiKey_None) io.AddKeyEvent(k.ui, down);
    if (down && !e->ctrlKey && !e->metaKey && e->key[0] && (static_cast<unsigned char>(e->key[0]) >= 0x80 || !e->key[1]))
        io.AddInputCharactersUTF8(e->key);
    if (k.vk && !(down && e->repeat)) g_input->onKey(static_cast<UINT>(k.vk), down);
    return k.vk != 0 && !e->ctrlKey && !e->metaKey;  // no page scrolling, but keep the browser's shortcuts
}

EM_BOOL onMouse(int type, const EmscriptenMouseEvent* e, void*) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(static_cast<float>(e->targetX) * g_dpr, static_cast<float>(e->targetY) * g_dpr);
    if (type == EMSCRIPTEN_EVENT_MOUSEMOVE) {
        if (g_locked) g_input->onRawMouse(e->movementX, e->movementY);
        return EM_TRUE;
    }
    static const int vks[] = {VK_LBUTTON, VK_MBUTTON, VK_RBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    static const int ui[] = {0, 2, 1, 3, 4};
    if (e->button < 5) {
        const bool down = type == EMSCRIPTEN_EVENT_MOUSEDOWN;
        g_input->onKey(static_cast<UINT>(vks[e->button]), down);
        io.AddMouseButtonEvent(ui[e->button], down);
    }
    return EM_TRUE;
}

EM_BOOL onWheelEvent(int, const EmscriptenWheelEvent* e, void*) {
    const float notches = e->deltaY > 0 ? -1.0f : e->deltaY < 0 ? 1.0f : 0.0f;
    g_input->onWheel(notches);
    ImGui::GetIO().AddMouseWheelEvent(0, notches);
    return EM_TRUE;
}

EM_BOOL onLock(int, const EmscriptenPointerlockChangeEvent* e, void*) {
    // Esc frees the mouse without telling the page about the key: hand it on, so the pause menu opens.
    if (g_locked && !e->isActive && g_input->captured()) {
        g_input->onKey(VK_ESCAPE, true);
        g_input->onKey(VK_ESCAPE, false);
    }
    g_locked = e->isActive;
    g_asked = false;
    return EM_TRUE;
}

EM_BOOL onLockError(int, const void*, void*) {
    g_asked = false;
    g_input->setCaptured(nullptr, false);  // the browser said no: show "Click to play" again
    return EM_TRUE;
}

EM_BOOL onBlur(int, const EmscriptenFocusEvent*, void*) {
    g_input->releaseAll();
    return EM_TRUE;
}

} // namespace

float webPixelRatio() { return g_dpr; }

// ---------------------------------------------------------------- window (the page's canvas)

bool Window::create(const wchar_t*, int, int, Input* input) {
    input_ = g_input = input;
    pumpMessages();
    resized_ = false;
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKeyEvent);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKeyEvent);
    emscripten_set_mousedown_callback("#canvas", nullptr, EM_TRUE, onMouse);
    emscripten_set_mouseup_callback("#canvas", nullptr, EM_TRUE, onMouse);
    emscripten_set_mousemove_callback("#canvas", nullptr, EM_TRUE, onMouse);
    emscripten_set_wheel_callback("#canvas", nullptr, EM_TRUE, onWheelEvent);
    emscripten_set_pointerlockchange_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, EM_TRUE, onLock);
    emscripten_set_pointerlockerror_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, EM_TRUE, onLockError);
    emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onBlur);
    return true;
}

void Window::destroy() {}

bool Window::pumpMessages() {  // events arrive by callback; this follows the canvas size and the mouse capture
    if (g_input->captured() && !g_locked && !g_asked) {
        g_asked = true;
        lockPointer();
    } else if (!g_input->captured() && g_locked) {
        emscripten_exit_pointerlock();
    }
    double cssW = 0, cssH = 0;
    emscripten_get_element_css_size("#canvas", &cssW, &cssH);
    g_dpr = static_cast<float>(std::min(2.0, emscripten_get_device_pixel_ratio()));
    const int w = std::max(1, static_cast<int>(std::lround(cssW * g_dpr))), h = std::max(1, static_cast<int>(std::lround(cssH * g_dpr)));
    if (w != width_ || h != height_) {
        width_ = w;
        height_ = h;
        resized_ = true;
        emscripten_set_canvas_element_size("#canvas", w, h);
    }
    return true;
}

void Window::setDisplayMode(bool, int, int) {}  // the web site has its own fullscreen button

} // namespace at
