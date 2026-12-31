// Dear ImGui in the browser: input arrives in PlatformWeb.cpp, this draws with WebGL 2.
#include "platform/Ui.h"

#include "core/Log.h"
#include "platform/Window.h"
#include "render/Renderer.h"

#include <GLES3/gl3.h>
#include <emscripten.h>

#include <algorithm>
#include <cstddef>

namespace at {

namespace {

GLuint g_prog = 0, g_vao = 0, g_vb = 0, g_ib = 0;
GLint g_scale = -1;
Window* g_window = nullptr;
double g_last = 0;

const char kVs[] = R"(#version 300 es
layout(location=0) in vec2 pos; layout(location=1) in vec2 uv; layout(location=2) in vec4 col;
uniform vec2 scale; out vec2 uv0; out vec4 col0;
void main() { uv0 = uv; col0 = col; gl_Position = vec4(pos.x * scale.x - 1.0, 1.0 - pos.y * scale.y, 0, 1); })";
const char kFs[] = R"(#version 300 es
precision mediump float; in vec2 uv0; in vec4 col0; uniform sampler2D tex; out vec4 frag;
void main() { frag = col0 * texture(tex, uv0); })";

void updateTexture(ImTextureData* t) {
    if (t->Status == ImTextureStatus_WantCreate) {
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, t->Width, t->Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, t->GetPixels());
        t->SetTexID(static_cast<ImTextureID>(id));
        t->SetStatus(ImTextureStatus_OK);
    } else if (t->Status == ImTextureStatus_WantUpdates) {
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(t->TexID));
        glPixelStorei(GL_UNPACK_ROW_LENGTH, t->Width);
        for (const ImTextureRect& r : t->Updates)
            glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, t->GetPixelsAt(r.x, r.y));
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        t->SetStatus(ImTextureStatus_OK);
    } else if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames > 0) {
        const GLuint id = static_cast<GLuint>(t->TexID);
        glDeleteTextures(1, &id);
        t->SetTexID(ImTextureID_Invalid);
        t->SetStatus(ImTextureStatus_Destroyed);
    }
}

} // namespace

UiFonts uiInit(Window& window, Renderer&) {
    g_window = &window;
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    g_prog = glCreateProgram();
    for (auto [type, src] : {std::pair{GL_VERTEX_SHADER, kVs}, std::pair{GL_FRAGMENT_SHADER, kFs}}) {
        const GLuint s = glCreateShader(static_cast<GLenum>(type));
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        glAttachShader(g_prog, s);
    }
    glLinkProgram(g_prog);
    g_scale = glGetUniformLocation(g_prog, "scale");
    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);
    glGenBuffers(1, &g_vb);
    glGenBuffers(1, &g_ib);
    glBindBuffer(GL_ARRAY_BUFFER, g_vb);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_ib);
    for (GLuint i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), reinterpret_cast<void*>(offsetof(ImDrawVert, pos)));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), reinterpret_cast<void*>(offsetof(ImDrawVert, uv)));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(ImDrawVert), reinterpret_cast<void*>(offsetof(ImDrawVert, col)));
    ImFontConfig cfg;
    cfg.SizePixels = 20.0f;
    UiFonts f;
    f.body = io.Fonts->AddFontDefaultVector(&cfg);
    // Capitals only, so just for the logo, headings and the clock.
    f.title = io.Fonts->AddFontFromFileTTF("/assets/fonts/KenneyFuture.ttf", 44.0f);
    if (!f.title) f.title = f.body;
    return f;
}

void uiShutdown(Window&) {}

void uiNewFrame() {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(g_window->width()), static_cast<float>(g_window->height()));
    const double now = emscripten_get_now() / 1000.0;
    io.DeltaTime = static_cast<float>(std::clamp(now - g_last, 0.0001, 0.25));
    g_last = now;
}

void uiRender() {
    ImDrawData* d = ImGui::GetDrawData();
    glActiveTexture(GL_TEXTURE0);
    if (d->Textures)
        for (ImTextureData* t : *d->Textures)
            if (t->Status != ImTextureStatus_OK) updateTexture(t);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(g_prog);
    glUniform2f(g_scale, 2.0f / d->DisplaySize.x, 2.0f / d->DisplaySize.y);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vb);
    for (const ImDrawList* l : d->CmdLists) {
        glBufferData(GL_ARRAY_BUFFER, l->VtxBuffer.size_in_bytes(), l->VtxBuffer.Data, GL_STREAM_DRAW);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, l->IdxBuffer.size_in_bytes(), l->IdxBuffer.Data, GL_STREAM_DRAW);
        for (const ImDrawCmd& c : l->CmdBuffer) {
            if (c.UserCallback) continue;
            const int x = static_cast<int>(c.ClipRect.x), y = static_cast<int>(c.ClipRect.y);
            const int w = static_cast<int>(c.ClipRect.z) - x, h = static_cast<int>(c.ClipRect.w) - y;
            if (w <= 0 || h <= 0) continue;
            glScissor(x, static_cast<int>(d->DisplaySize.y) - y - h, w, h);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(c.GetTexID()));
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(c.ElemCount), GL_UNSIGNED_SHORT,
                           reinterpret_cast<const void*>(static_cast<uintptr_t>(c.IdxOffset) * sizeof(ImDrawIdx)));
        }
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
}

// Menus are laid out for a 1200 x 800 window; the page's frame is often much smaller.
float uiDpiScale(Window& w) {
    return std::clamp(std::min(static_cast<float>(w.width()) / 1200.0f, static_cast<float>(w.height()) / 800.0f), 0.5f, 3.0f);
}

void openFolder(const wchar_t*) {}

} // namespace at
