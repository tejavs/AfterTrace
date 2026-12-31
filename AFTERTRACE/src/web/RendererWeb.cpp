#include "web/RendererWeb.h"

#include "asset/Animation.h"
#include "core/Log.h"
#include "render/Cull.h"
#include "web/ShadersWeb.h"

#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

using namespace DirectX;

namespace at {

namespace {

// The browser decodes PNG/JPEG on its own threads; until then the texture is white.
EM_JS(void, uploadImage, (unsigned id, const uint8_t* bytes, int size, const char* mime), {
    const blob = new Blob([HEAPU8.slice(bytes, bytes + size)], {type: UTF8ToString(mime)});
    createImageBitmap(blob, {premultiplyAlpha: 'none', colorSpaceConversion: 'none'}).then(img => {
        const prev = GLctx.getParameter(GLctx.TEXTURE_BINDING_2D);
        GLctx.bindTexture(GLctx.TEXTURE_2D, GL.textures[id]);
        GLctx.texImage2D(GLctx.TEXTURE_2D, 0, GLctx.SRGB8_ALPHA8, GLctx.RGBA, GLctx.UNSIGNED_BYTE, img);
        GLctx.generateMipmap(GLctx.TEXTURE_2D);
        GLctx.bindTexture(GLctx.TEXTURE_2D, prev);
    });
});

unsigned buffer(GLenum target, const void* data, size_t size) {
    unsigned b = 0;
    glGenBuffers(1, &b);
    glBindBuffer(target, b);
    glBufferData(target, static_cast<GLsizeiptr>(size), data, GL_STATIC_DRAW);
    return b;
}

void floats(unsigned index, int count, size_t stride, size_t offset) {
    glEnableVertexAttribArray(index);
    glVertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride), reinterpret_cast<const void*>(offset));
}

struct GpuInstance {
    XMFLOAT4 centerGlow, size, color;
};

void opaque() {
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

void additive(bool depthTest) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    if (depthTest) glEnable(GL_DEPTH_TEST);
    else glDisable(GL_DEPTH_TEST);
}

} // namespace

Renderer::Program Renderer::build(const char* vs, const char* fs) const {
    Program p;
    p.id = glCreateProgram();
    for (auto [type, src] : {std::pair{GL_VERTEX_SHADER, vs}, std::pair{GL_FRAGMENT_SHADER, fs}}) {
        const GLuint s = glCreateShader(static_cast<GLenum>(type));
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char msg[1024];
            glGetShaderInfoLog(s, sizeof(msg), nullptr, msg);
            logf("Shader: %s", msg);
        }
        glAttachShader(p.id, s);
    }
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        logf("Shader link failed");
        glDeleteProgram(p.id);
        p.id = 0;
        return p;
    }
    p.viewProj = glGetUniformLocation(p.id, "viewProj");
    p.camPos = glGetUniformLocation(p.id, "camPos");
    p.lightDir = glGetUniformLocation(p.id, "lightDir");
    p.fog = glGetUniformLocation(p.id, "fog");
    p.world = glGetUniformLocation(p.id, "world");
    p.color = glGetUniformLocation(p.id, "color");
    p.params = glGetUniformLocation(p.id, "params");
    const GLuint bones = glGetUniformBlockIndex(p.id, "Bones");
    if (bones != GL_INVALID_INDEX) glUniformBlockBinding(p.id, bones, 0);
    return p;
}

void Renderer::use(const Program& p) const {
    glUseProgram(p.id);
    glUniformMatrix4fv(p.viewProj, 1, GL_FALSE, &viewProj_.m[0][0]);
    glUniform4fv(p.camPos, 1, &camPos_.x);
    glUniform4fv(p.lightDir, 1, &lightDir_.x);
    glUniform4fv(p.fog, 1, &kFogColor.x);
}

bool Renderer::init(HWND, int width, int height, bool) {
    EmscriptenWebGLContextAttributes a;
    emscripten_webgl_init_context_attributes(&a);
    a.majorVersion = 2;
    a.alpha = a.depth = a.stencil = a.antialias = false;  // the 3D picture has its own depth buffer
    a.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
    const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &a);
    if (ctx <= 0) return false;
    emscripten_webgl_make_context_current(ctx);
    emscripten_webgl_enable_extension(ctx, "EXT_texture_filter_anisotropic");
    logf("GPU: %s", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));

    world_ = build(shaders::kWorldVs, shaders::kWorldFs);
    fx_ = build(shaders::kFxVs, shaders::kFxFs);
    mesh_ = build(shaders::kMeshVs, shaders::kMeshFs);
    holo_ = build(shaders::kMeshVs, shaders::kHoloFs);
    present_ = build(shaders::kPresentVs, shaders::kPresentFs);
    if (!world_.id || !fx_.id || !mesh_.id || !holo_.id || !present_.id) return false;

    // Unit cube, 4 vertices per face so each face has a flat normal.
    std::vector<XMFLOAT3> verts;  // position, normal
    std::vector<uint16_t> indices;
    for (const XMFLOAT3& nf : {XMFLOAT3{1, 0, 0}, XMFLOAT3{-1, 0, 0}, XMFLOAT3{0, 1, 0}, XMFLOAT3{0, -1, 0}, XMFLOAT3{0, 0, 1},
                               XMFLOAT3{0, 0, -1}}) {
        const XMVECTOR n = XMLoadFloat3(&nf);
        const XMVECTOR u = std::fabs(nf.y) > 0.5f ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0);
        const XMVECTOR v = XMVector3Cross(n, u);
        const auto base = static_cast<uint16_t>(verts.size() / 2);
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& c : corners) {
            XMFLOAT3 p;
            XMStoreFloat3(&p, XMVectorScale(XMVectorAdd(n, XMVectorAdd(XMVectorScale(u, c[0]), XMVectorScale(v, c[1]))), 0.5f));
            verts.push_back(p);
            verts.push_back(nf);
        }
        for (int i : {0, 1, 2, 0, 2, 3}) indices.push_back(static_cast<uint16_t>(base + i));
    }
    glGenVertexArrays(1, &cubeVao_);
    glBindVertexArray(cubeVao_);
    buffer(GL_ARRAY_BUFFER, verts.data(), verts.size() * sizeof(XMFLOAT3));
    floats(0, 3, 24, 0);
    floats(1, 3, 24, 12);
    buffer(GL_ELEMENT_ARRAY_BUFFER, indices.data(), indices.size() * 2);
    instanceVb_ = buffer(GL_ARRAY_BUFFER, nullptr, 16);
    for (unsigned i = 0; i < 3; ++i) {
        floats(2 + i, 4, sizeof(GpuInstance), i * 16);
        glVertexAttribDivisor(2 + i, 1);
    }

    glGenVertexArrays(1, &fxVao_);
    glBindVertexArray(fxVao_);
    fxVb_ = buffer(GL_ARRAY_BUFFER, nullptr, 16);
    floats(0, 3, sizeof(FxVertex), offsetof(FxVertex, pos));
    floats(1, 3, sizeof(FxVertex), offsetof(FxVertex, nrm));
    floats(2, 4, sizeof(FxVertex), offsetof(FxVertex, color));
    floats(3, 4, sizeof(FxVertex), offsetof(FxVertex, params));
    glGenVertexArrays(1, &emptyVao_);

    glGenBuffers(1, &bonesUb_);
    glBindBuffer(GL_UNIFORM_BUFFER, bonesUb_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(XMFLOAT4X4) * kMaxBones, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, bonesUb_);

    const uint32_t white = 0xFFFFFFFF;
    glGenTextures(1, &whiteTex_);
    glBindTexture(GL_TEXTURE_2D, whiteTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

    XMStoreFloat4(&lightDir_, XMVector3Normalize(XMVectorSet(-0.55f, -0.62f, 0.56f, 0)));
    glGenFramebuffers(1, &fbo_);
    resize(width, height);
    return true;
}

void Renderer::createTargets() {
    sceneW_ = std::max(1, static_cast<int>(std::lround(static_cast<float>(width_) * scale_)));
    sceneH_ = std::max(1, static_cast<int>(std::lround(static_cast<float>(height_) * scale_)));
    if (colorTex_) glDeleteTextures(1, &colorTex_);
    if (depthRb_) glDeleteRenderbuffers(1, &depthRb_);
    glGenTextures(1, &colorTex_);
    glBindTexture(GL_TEXTURE_2D, colorTex_);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_SRGB8_ALPHA8, sceneW_, sceneH_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenRenderbuffers(1, &depthRb_);
    glBindRenderbuffer(GL_RENDERBUFFER, depthRb_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, sceneW_, sceneH_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) logf("Renderer: frame buffer incomplete");
}

void Renderer::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    width_ = width;
    height_ = height;
    createTargets();
}

void Renderer::setRenderScale(float s) {
    scale_ = std::clamp(s, 0.25f, 1.0f);
    createTargets();
}

void Renderer::beginFrame(const Camera& cam, float timeSeconds) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, sceneW_, sceneH_);
    opaque();
    glClearColor(kFogColor.x, kFogColor.y, kFogColor.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const float vfov = 2.0f * std::atan(std::tan(XMConvertToRadians(cam.fovDeg) * 0.5f) / aspect);
    const XMVECTOR fwd = XMVectorSet(std::cos(cam.pitch) * std::sin(cam.yaw), std::sin(cam.pitch),
                                     std::cos(cam.pitch) * std::cos(cam.yaw), 0);
    const XMMATRIX view = XMMatrixLookToLH(XMLoadFloat3(&cam.pos), fwd, XMVectorSet(0, 1, 0, 0));
    // Row-vector matrices in memory are what GLSL reads as column-vector ones: no transpose needed.
    XMStoreFloat4x4(&viewProj_, XMMatrixMultiply(view, XMMatrixPerspectiveFovLH(vfov, aspect, 0.05f, 400.0f)));
    camPos_ = {cam.pos.x, cam.pos.y, cam.pos.z, timeSeconds};
}

void Renderer::clearDepth() {
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
}

void Renderer::beginUI() {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width_, height_);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(present_.id);
    glBindVertexArray(emptyVao_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, colorTex_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void Renderer::drawBoxes(const std::vector<BoxInstance>& boxes) {
    if (boxes.empty()) return;
    std::vector<GpuInstance> data;
    data.reserve(boxes.size());
    for (const BoxInstance& b : boxes)
        data.push_back({{b.center.x, b.center.y, b.center.z, b.glow}, {b.size.x, b.size.y, b.size.z, 0}, b.color});
    glBindBuffer(GL_ARRAY_BUFFER, instanceVb_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * sizeof(GpuInstance)), data.data(), GL_STREAM_DRAW);
    opaque();
    use(world_);
    glBindVertexArray(cubeVao_);
    glDrawElementsInstanced(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr, static_cast<GLsizei>(data.size()));
}

void Renderer::drawFx(const std::vector<FxVertex>& triangles, bool depthTest) {
    if (triangles.empty()) return;
    glBindBuffer(GL_ARRAY_BUFFER, fxVb_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(triangles.size() * sizeof(FxVertex)), triangles.data(), GL_STREAM_DRAW);
    additive(depthTest);
    use(fx_);
    glBindVertexArray(fxVao_);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(triangles.size()));
    opaque();
}

// ============================================================================ models

struct Renderer::PreparedModel {
    GpuModel gpu;
};

int Renderer::createModel(const ModelData& model) {
    const auto prepared = prepareModel(model);
    return prepared ? finishModel(*prepared) : -1;
}

std::shared_ptr<Renderer::PreparedModel> Renderer::prepareModel(const ModelData& model) const {
    auto out = std::make_shared<PreparedModel>();
    GpuModel& g = out->gpu;
    for (const MeshData& m : model.meshes) {
        GpuMesh gm;
        gm.primitives = m.primitives;
        gm.skinned = m.skinned;
        if (!m.vertices.empty() && !m.indices.empty()) {
            glGenVertexArrays(1, &gm.vao);
            glBindVertexArray(gm.vao);
            buffer(GL_ARRAY_BUFFER, m.vertices.data(), m.vertices.size() * sizeof(MeshVertex));
            floats(0, 3, sizeof(MeshVertex), offsetof(MeshVertex, pos));
            floats(1, 3, sizeof(MeshVertex), offsetof(MeshVertex, nrm));
            floats(2, 2, sizeof(MeshVertex), offsetof(MeshVertex, uv));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, color)));
            glEnableVertexAttribArray(4);
            glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, sizeof(MeshVertex), reinterpret_cast<const void*>(offsetof(MeshVertex, joints)));
            floats(5, 4, sizeof(MeshVertex), offsetof(MeshVertex, weights));
            buffer(GL_ELEMENT_ARRAY_BUFFER, m.indices.data(), m.indices.size() * sizeof(uint32_t));
            glBindVertexArray(0);
        }
        g.meshes.push_back(std::move(gm));
    }
    g.nodes = model.nodes;
    g.materials = model.materials;
    for (const ImageData& img : model.images) {
        unsigned t = 0;
        if (!img.bytes.empty()) {
            const uint32_t white = 0xFFFFFFFF;
            glGenTextures(1, &t);
            glBindTexture(GL_TEXTURE_2D, t);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameterf(GL_TEXTURE_2D, 0x84FE /* TEXTURE_MAX_ANISOTROPY_EXT */, 4.0f);
            uploadImage(t, img.bytes.data(), static_cast<int>(img.bytes.size()), img.mime.c_str());
        }
        g.textures.push_back(t);
    }
    Pose rest;
    restPose(model, rest);
    globalMatrices(model, rest, g.restGlobals);
    return out;
}

int Renderer::finishModel(PreparedModel& prepared) {
    models_.push_back(std::move(prepared.gpu));
    return static_cast<int>(models_.size()) - 1;
}

void Renderer::drawModelStatic(int handle, const XMFLOAT4X4& world, const ModelStyle& style) {
    if (handle < 0 || static_cast<size_t>(handle) >= models_.size()) return;
    static const std::vector<XMFLOAT4X4> kNoSkin;
    drawModel(handle, world, models_[static_cast<size_t>(handle)].restGlobals, kNoSkin, style);
}

void Renderer::drawModel(int handle, const XMFLOAT4X4& world, const std::vector<XMFLOAT4X4>& nodeGlobals,
                         const std::vector<XMFLOAT4X4>& skin, const ModelStyle& style) {
    if (handle < 0 || static_cast<size_t>(handle) >= models_.size()) return;
    const GpuModel& g = models_[static_cast<size_t>(handle)];
    const bool holo = style.mode == ModelStyle::Hologram;
    const Program& prog = holo ? holo_ : mesh_;
    if (holo) additive(style.depthTest);
    else opaque();
    use(prog);
    glActiveTexture(GL_TEXTURE0);
    if (!skin.empty()) {
        glBindBuffer(GL_UNIFORM_BUFFER, bonesUb_);
        glBufferSubData(GL_UNIFORM_BUFFER, 0,
                        static_cast<GLsizeiptr>(std::min<size_t>(skin.size(), kMaxBones) * sizeof(XMFLOAT4X4)), skin.data());
    }

    const SceneView view(viewProj_, XMFLOAT3{camPos_.x, camPos_.y, camPos_.z});
    const XMMATRIX worldM = XMLoadFloat4x4(&world);
    for (size_t ni = 0; ni < g.nodes.size(); ++ni) {
        const ModelNode& node = g.nodes[ni];
        if (node.mesh < 0 || static_cast<size_t>(node.mesh) >= g.meshes.size()) continue;
        if (node.mesh < 32 && (style.hiddenMeshes >> node.mesh) & 1u) continue;
        const GpuMesh& mesh = g.meshes[static_cast<size_t>(node.mesh)];
        if (!mesh.vao) continue;
        const bool skinned = mesh.skinned && node.skin >= 0 && !skin.empty();
        XMFLOAT4X4 objWorld = world;
        if (!skinned && ni < nodeGlobals.size()) XMStoreFloat4x4(&objWorld, XMMatrixMultiply(XMLoadFloat4x4(&nodeGlobals[ni]), worldM));
        glUniformMatrix4fv(prog.world, 1, GL_FALSE, &objWorld.m[0][0]);
        glBindVertexArray(mesh.vao);
        for (size_t pi = 0; pi < mesh.primitives.size(); ++pi) {
            const Primitive& p = mesh.primitives[pi];
            if (!view.draws(p)) continue;
            // Neighbouring parts with the same material go out in one call.
            uint32_t count = p.indexCount;
            while (p.bounded && pi + 1 < mesh.primitives.size()) {
                const Primitive& q = mesh.primitives[pi + 1];
                if (q.material != p.material || !view.draws(q)) break;
                count += q.indexCount;
                ++pi;
            }
            const Material* mat = p.material >= 0 && static_cast<size_t>(p.material) < g.materials.size()
                                      ? &g.materials[static_cast<size_t>(p.material)] : nullptr;
            unsigned tex = 0;
            if (!holo && mat && mat->image >= 0 && static_cast<size_t>(mat->image) < g.textures.size())
                tex = g.textures[static_cast<size_t>(mat->image)];
            glBindTexture(GL_TEXTURE_2D, tex ? tex : whiteTex_);
            XMFLOAT4 color = style.tint;
            if (!holo && mat) color = {mat->baseColor.x * color.x, mat->baseColor.y * color.y, mat->baseColor.z * color.z, 1};
            glUniform4fv(prog.color, 1, &color.x);
            glUniform4f(prog.params, skinned ? 1.0f : 0.0f, style.pattern,
                        std::max(style.emissive, mat && !holo ? mat->emissive : 0.0f), tex ? 1.0f : 0.0f);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(count), GL_UNSIGNED_INT,
                           reinterpret_cast<const void*>(static_cast<uintptr_t>(p.firstIndex) * 4));
        }
    }
    glBindVertexArray(0);
    opaque();
}

} // namespace at
