#include "platform/Ui.h"

#include "platform/Window.h"
#include "render/Renderer.h"

#include <windows.h>
#include <shellapi.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <filesystem>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace at {

UiFonts uiInit(Window& window, Renderer& renderer) {
    ImGui_ImplWin32_Init(window.hwnd());
    ImGui_ImplDX11_Init(renderer.device(), renderer.context());
    window.setMessageHook([](HWND h, UINT m, WPARAM w, LPARAM l) { return ImGui_ImplWin32_WndProcHandler(h, m, w, l) != 0; });

    wchar_t winDir[MAX_PATH] = {};
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::filesystem::path fonts = std::filesystem::path(winDir) / L"Fonts";
    auto load = [&](const wchar_t* file, float size) -> ImFont* {
        const auto u8 = (fonts / file).u8string();
        return std::filesystem::exists(fonts / file)
                   ? ImGui::GetIO().Fonts->AddFontFromFileTTF(reinterpret_cast<const char*>(u8.c_str()), size) : nullptr;
    };
    UiFonts f;
    f.body = load(L"segoeui.ttf", 20.0f);
    if (!f.body) f.body = ImGui::GetIO().Fonts->AddFontDefault();
    f.title = load(L"segoeuib.ttf", 44.0f);
    if (!f.title) f.title = f.body;
    return f;
}

void uiShutdown(Window& window) {
    window.setMessageHook(nullptr);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
}

void uiNewFrame() {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
}

void uiRender() { ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData()); }

float uiDpiScale(Window& window) { return std::max(1.0f, ImGui_ImplWin32_GetDpiScaleForHwnd(window.hwnd())); }

void openFolder(const wchar_t* path) { ShellExecuteW(nullptr, L"open", path, nullptr, nullptr, SW_SHOWNORMAL); }

} // namespace at
