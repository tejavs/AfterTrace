#pragma once
// Browser renderer (WebGL 2) with the same interface and look as render/Renderer.h (Direct3D 11).
#include "asset/Model.h"
#include "render/RenderTypes.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace at {

class Renderer {
public:
    bool init(HWND, int width, int height, bool vsync);
    void shutdown() {}
    void resize(int width, int height);
    void setVsync(bool) {}  // the browser decides
    void setRenderScale(float s);  // 3D resolution relative to the canvas (weak graphics chips)

    void beginFrame(const Camera& cam, float timeSeconds);
    void drawBoxes(const std::vector<BoxInstance>& boxes);
    void drawFx(const std::vector<FxVertex>& triangles, bool depthTest = true);
    void endFrame() {}
    void clearDepth();

    int createModel(const ModelData& model);
    struct PreparedModel;
    std::shared_ptr<PreparedModel> prepareModel(const ModelData& model) const;
    int finishModel(PreparedModel& prepared);
    void drawModel(int handle, const DirectX::XMFLOAT4X4& world, const std::vector<DirectX::XMFLOAT4X4>& nodeGlobals,
                   const std::vector<DirectX::XMFLOAT4X4>& skin, const ModelStyle& style);
    void drawModelStatic(int handle, const DirectX::XMFLOAT4X4& world, const ModelStyle& style);

    void beginUI();  // puts the finished 3D picture on the canvas; the UI is drawn straight onto it
    bool saveScreenshot(const std::wstring&) { return false; }

private:
    struct GpuMesh {
        unsigned vao = 0;
        std::vector<Primitive> primitives;
        bool skinned = false;
    };
    struct GpuModel {
        std::vector<GpuMesh> meshes;
        std::vector<ModelNode> nodes;
        std::vector<Material> materials;
        std::vector<unsigned> textures;
        std::vector<DirectX::XMFLOAT4X4> restGlobals;
    };
    struct Program {
        unsigned id = 0;
        int viewProj = -1, camPos = -1, lightDir = -1, fog = -1, world = -1, color = -1, params = -1;
    };
    Program build(const char* vs, const char* fs) const;
    void use(const Program& p) const;
    void createTargets();

    int width_ = 1, height_ = 1, sceneW_ = 1, sceneH_ = 1;
    float scale_ = 1;
    unsigned fbo_ = 0, colorTex_ = 0, depthRb_ = 0, emptyVao_ = 0;
    unsigned cubeVao_ = 0, instanceVb_ = 0, fxVao_ = 0, fxVb_ = 0, bonesUb_ = 0, whiteTex_ = 0;
    Program world_, fx_, mesh_, holo_, present_;
    DirectX::XMFLOAT4X4 viewProj_{};
    DirectX::XMFLOAT4 camPos_{}, lightDir_{};
    std::vector<GpuModel> models_;
};

} // namespace at
