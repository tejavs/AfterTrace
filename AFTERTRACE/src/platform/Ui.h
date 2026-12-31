#pragma once
// Connects Dear ImGui to the window and renderer of this platform (Ui.cpp: Windows, web/UiWeb.cpp: browser).
#include <imgui.h>

namespace at {

class Renderer;
class Window;

struct UiFonts {
    ImFont* body = nullptr;
    ImFont* title = nullptr;
};
UiFonts uiInit(Window& window, Renderer& renderer);  // after ImGui::CreateContext
void uiShutdown(Window& window);
void uiNewFrame();
void uiRender();
float uiDpiScale(Window& window);
void openFolder(const wchar_t* path);

} // namespace at
