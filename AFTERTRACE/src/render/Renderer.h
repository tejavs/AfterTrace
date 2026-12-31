#pragma once
#ifdef __EMSCRIPTEN__
#include "web/RendererWeb.h"
#else
#include <windows.h>
#include <d3d11.h>
#include <DirectXMath.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <vector>

#include "asset/Model.h"
#include "render/RenderTypes.h"

namespace at {

using Microsoft::WRL::ComPtr;

class Renderer {
public:
    bool init(HWND hwnd, int width, int height, bool vsync);
    void shutdown();
    void resize(int width, int height);
    void setVsync(bool v) { vsync_ = v; }

    void beginFrame(const Camera& cam, float timeSeconds);
    void drawBoxes(const std::vector<BoxInstance>& boxes);
    // Additive glowing triangles. depthTest=false draws through walls (Pulse Scan).
    void drawFx(const std::vector<FxVertex>& triangles, bool depthTest = true);
    void endFrame();
    // Clears depth only: things drawn afterwards (the first-person gun) are never hidden by the world.
    void clearDepth();

    // ---- Models (glTF). Upload once, draw many times.
    int createModel(const ModelData& model);  // returns a handle, -1 on failure
    // The slow part of createModel (buffers, image decoding). Safe on any thread with COM initialised.
    struct PreparedModel;
    std::shared_ptr<PreparedModel> prepareModel(const ModelData& model) const;
    int finishModel(PreparedModel& prepared);  // main thread: uploads the textures and returns the handle
    // Draws every mesh of the model. nodeGlobals: model-space node matrices (from the pose);
    // skin: skinning matrices for skinned meshes (may be empty = bind pose).
    void drawModel(int handle, const DirectX::XMFLOAT4X4& world, const std::vector<DirectX::XMFLOAT4X4>& nodeGlobals,
                   const std::vector<DirectX::XMFLOAT4X4>& skin, const ModelStyle& style);
    // Same, using the model's rest pose for rigid meshes.
    void drawModelStatic(int handle, const DirectX::XMFLOAT4X4& world, const ModelStyle& style);

    // Switches to the non-sRGB view of the back buffer for UI drawing (UI colours are sRGB already).
    void beginUI();

    // Saves the current back buffer as PNG (call after drawing, before endFrame).
    bool saveScreenshot(const std::wstring& path);

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return ctx_.Get(); }

    static ComPtr<ID3DBlob> compileShader(const char* src, size_t len, const char* entry, const char* target);

private:
    struct GpuMesh {
        ComPtr<ID3D11Buffer> vb, ib;
        std::vector<Primitive> primitives;
        bool skinned = false;
    };
    struct GpuModel {
        std::vector<GpuMesh> meshes;
        std::vector<ModelNode> nodes;
        std::vector<Material> materials;
        std::vector<ComPtr<ID3D11ShaderResourceView>> textures;  // per image
        std::vector<DirectX::XMFLOAT4X4> restGlobals;
    };

    bool createModelPipeline();
    struct DecodedImage {
        UINT w = 0, h = 0;  // 0 = could not be read
        std::vector<uint8_t> pixels;
    };
    static DecodedImage decodeImage(const ImageData& image);
    ComPtr<ID3D11ShaderResourceView> createTexture(const DecodedImage& image);
    bool createTargets(int width, int height);
    bool createPipeline();

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<ID3D11RenderTargetView> uiRtv_;
    ComPtr<ID3D11Texture2D> depthTex_;
    ComPtr<ID3D11DepthStencilView> dsv_;

    ComPtr<ID3D11VertexShader> worldVS_;
    ComPtr<ID3D11PixelShader> worldPS_;
    ComPtr<ID3D11InputLayout> worldLayout_;
    ComPtr<ID3D11Buffer> cubeVB_, cubeIB_, instanceVB_, frameCB_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> depthState_;
    UINT instanceCapacity_ = 0;

    ComPtr<ID3D11VertexShader> fxVS_;
    ComPtr<ID3D11PixelShader> fxPS_;
    ComPtr<ID3D11InputLayout> fxLayout_;
    ComPtr<ID3D11Buffer> fxVB_;
    ComPtr<ID3D11BlendState> additive_;
    ComPtr<ID3D11DepthStencilState> fxDepthTest_, fxNoDepth_;
    UINT fxCapacity_ = 0;

    ComPtr<ID3D11VertexShader> meshVS_;
    ComPtr<ID3D11PixelShader> meshPS_, holoPS_;
    ComPtr<ID3D11InputLayout> meshLayout_;
    ComPtr<ID3D11Buffer> objectCB_, bonesCB_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11ShaderResourceView> whiteTex_;
    std::vector<GpuModel> models_;
    DirectX::XMFLOAT3 eye_{};
    DirectX::XMFLOAT4X4 viewProj_{};  // this frame's, for culling

    int width_ = 0, height_ = 0;
    bool vsync_ = true;
    bool tearingSupported_ = false;
    UINT swapFlags_ = 0;
};

} // namespace at

#endif // !__EMSCRIPTEN__
