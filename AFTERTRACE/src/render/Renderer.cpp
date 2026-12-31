#include "render/Renderer.h"
#include "render/Shaders.h"
#include "core/Log.h"

#include <d3dcompiler.h>
#include <dxgi1_5.h>
#include <wincodec.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>

using namespace DirectX;

namespace at {

namespace {

struct Vertex {
    XMFLOAT3 pos;
    XMFLOAT3 nrm;
};

struct GpuInstance {
    XMFLOAT4 centerGlow;
    XMFLOAT4 size;
    XMFLOAT4 color;
};

struct FrameConstants {
    XMFLOAT4X4 viewProj;
    XMFLOAT4 camPos;
    XMFLOAT4 lightDir;
    XMFLOAT4 fog;
};

// Linear-space colours (the back buffer view is sRGB).

ComPtr<ID3DBlob> compile(const char* src, size_t len, const char* entry, const char* target) {
    return Renderer::compileShader(src, len, entry, target);
}

} // namespace

ComPtr<ID3DBlob> Renderer::compileShader(const char* src, size_t len, const char* entry, const char* target) {
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifdef _DEBUG
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
    ComPtr<ID3DBlob> code, errors;
    HRESULT hr = D3DCompile(src, len, "world.hlsl", nullptr, nullptr, entry, target, flags, 0,
                            &code, &errors);
    if (FAILED(hr)) {
        logf("Shader compile failed (%s): %s", entry,
             errors ? static_cast<const char*>(errors->GetBufferPointer()) : "unknown error");
        return nullptr;
    }
    return code;
}

bool Renderer::init(HWND hwnd, int width, int height, bool vsync) {
    vsync_ = vsync;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
                                   2, D3D11_SDK_VERSION, &device_, &got, &ctx_);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG)) {
        // Debug layer not installed: continue without it.
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2,
                               D3D11_SDK_VERSION, &device_, &got, &ctx_);
    }
    if (FAILED(hr)) {
        logf("D3D11CreateDevice failed: 0x%08X", static_cast<unsigned>(hr));
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    device_.As(&dxgiDevice);
    dxgiDevice->GetAdapter(&adapter);
    adapter->GetParent(IID_PPV_ARGS(&factory));

    DXGI_ADAPTER_DESC ad{};
    adapter->GetDesc(&ad);
    logf("GPU: %ls (feature level %X)", ad.Description, static_cast<unsigned>(got));

    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(factory.As(&factory5))) {
        BOOL allow = FALSE;
        if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow,
                                                    sizeof(allow))))
            tearingSupported_ = allow == TRUE;
    }
    swapFlags_ = tearingSupported_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = width;
    sd.Height = height;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Flags = swapFlags_;
    hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &sd, nullptr, nullptr, &swap_);
    if (FAILED(hr)) {
        logf("CreateSwapChainForHwnd failed: 0x%08X", static_cast<unsigned>(hr));
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    return createTargets(width, height) && createPipeline();
}

void Renderer::shutdown() {
    if (ctx_) ctx_->ClearState();
    *this = Renderer{};
}

bool Renderer::createTargets(int width, int height) {
    width_ = width > 0 ? width : 1;
    height_ = height > 0 ? height : 1;

    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_RENDER_TARGET_VIEW_DESC rd{};
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(device_->CreateRenderTargetView(back.Get(), &rd, &rtv_))) return false;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (FAILED(device_->CreateRenderTargetView(back.Get(), &rd, &uiRtv_))) return false;

    D3D11_TEXTURE2D_DESC dd{};
    dd.Width = width_;
    dd.Height = height_;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.SampleDesc.Count = 1;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(device_->CreateTexture2D(&dd, nullptr, &depthTex_))) return false;
    if (FAILED(device_->CreateDepthStencilView(depthTex_.Get(), nullptr, &dsv_))) return false;
    return true;
}

void Renderer::resize(int width, int height) {
    if (!swap_ || width <= 0 || height <= 0) return;
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
    uiRtv_.Reset();
    dsv_.Reset();
    depthTex_.Reset();
    HRESULT hr = swap_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, swapFlags_);
    if (FAILED(hr)) logf("ResizeBuffers failed: 0x%08X", static_cast<unsigned>(hr));
    createTargets(width, height);
}

bool Renderer::createPipeline() {
    auto vs = compile(shaders::kWorld, sizeof(shaders::kWorld) - 1, "VSMain", "vs_5_0");
    auto ps = compile(shaders::kWorld, sizeof(shaders::kWorld) - 1, "PSMain", "ps_5_0");
    if (!vs || !ps) return false;
    device_->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &worldVS_);
    device_->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &worldPS_);

    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (FAILED(device_->CreateInputLayout(layout, static_cast<UINT>(std::size(layout)),
                                          vs->GetBufferPointer(), vs->GetBufferSize(),
                                          &worldLayout_)))
        return false;

    // Unit cube centred on the origin, 4 vertices per face so each face has a flat normal.
    std::vector<Vertex> verts;
    std::vector<uint16_t> indices;
    const XMFLOAT3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const XMFLOAT3& nf : normals) {
        XMVECTOR n = XMLoadFloat3(&nf);
        XMVECTOR u = std::fabs(nf.y) > 0.5f ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0);
        XMVECTOR v = XMVector3Cross(n, u);
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        auto base = static_cast<uint16_t>(verts.size());
        for (const auto& c : corners) {
            Vertex vert;
            XMStoreFloat3(&vert.pos, (n + u * c[0] + v * c[1]) * 0.5f);
            vert.nrm = nf;
            verts.push_back(vert);
        }
        for (int i : {0, 1, 2, 0, 2, 3}) indices.push_back(static_cast<uint16_t>(base + i));
    }

    D3D11_BUFFER_DESC bd{};
    D3D11_SUBRESOURCE_DATA init{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(Vertex));
    init.pSysMem = verts.data();
    if (FAILED(device_->CreateBuffer(&bd, &init, &cubeVB_))) return false;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint16_t));
    init.pSysMem = indices.data();
    if (FAILED(device_->CreateBuffer(&bd, &init, &cubeIB_))) return false;

    D3D11_BUFFER_DESC cb{};
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cb.ByteWidth = sizeof(FrameConstants);
    if (FAILED(device_->CreateBuffer(&cb, nullptr, &frameCB_))) return false;

    // Boxes are closed solids; culling off keeps face winding from mattering.
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    device_->CreateRasterizerState(&rs, &raster_);

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ds.DepthFunc = D3D11_COMPARISON_LESS;
    device_->CreateDepthStencilState(&ds, &depthState_);

    // ---- glowing effects pipeline
    auto fvs = compile(shaders::kFx, sizeof(shaders::kFx) - 1, "VSMain", "vs_5_0");
    auto fps = compile(shaders::kFx, sizeof(shaders::kFx) - 1, "PSMain", "ps_5_0");
    if (!fvs || !fps) return false;
    device_->CreateVertexShader(fvs->GetBufferPointer(), fvs->GetBufferSize(), nullptr, &fxVS_);
    device_->CreatePixelShader(fps->GetBufferPointer(), fps->GetBufferSize(), nullptr, &fxPS_);
    const D3D11_INPUT_ELEMENT_DESC fxLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device_->CreateInputLayout(fxLayout, static_cast<UINT>(std::size(fxLayout)), fvs->GetBufferPointer(),
                                          fvs->GetBufferSize(), &fxLayout_)))
        return false;

    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;  // shader outputs premultiplied colour
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device_->CreateBlendState(&bl, &additive_);

    D3D11_DEPTH_STENCIL_DESC fd{};
    fd.DepthEnable = TRUE;
    fd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    fd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device_->CreateDepthStencilState(&fd, &fxDepthTest_);
    fd.DepthEnable = FALSE;
    device_->CreateDepthStencilState(&fd, &fxNoDepth_);
    return createModelPipeline();
}

void Renderer::drawFx(const std::vector<FxVertex>& triangles, bool depthTest) {
    if (triangles.empty()) return;
    auto count = static_cast<UINT>(triangles.size());
    if (count > fxCapacity_) {
        fxCapacity_ = count * 2;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = fxCapacity_ * sizeof(FxVertex);
        fxVB_.Reset();
        if (FAILED(device_->CreateBuffer(&bd, nullptr, &fxVB_))) {
            fxCapacity_ = 0;
            return;
        }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx_->Map(fxVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, triangles.data(), triangles.size() * sizeof(FxVertex));
    ctx_->Unmap(fxVB_.Get(), 0);

    ID3D11Buffer* vb = fxVB_.Get();
    UINT stride = sizeof(FxVertex), offset = 0;
    ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->IASetInputLayout(fxLayout_.Get());
    ctx_->VSSetShader(fxVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(fxPS_.Get(), nullptr, 0);
    ID3D11Buffer* cb = frameCB_.Get();
    ctx_->VSSetConstantBuffers(0, 1, &cb);
    ctx_->PSSetConstantBuffers(0, 1, &cb);
    ctx_->RSSetState(raster_.Get());
    const float factor[4] = {0, 0, 0, 0};
    ctx_->OMSetBlendState(additive_.Get(), factor, 0xFFFFFFFF);
    ctx_->OMSetDepthStencilState(depthTest ? fxDepthTest_.Get() : fxNoDepth_.Get(), 0);
    ctx_->Draw(count, 0);
    ctx_->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
}

void Renderer::beginFrame(const Camera& cam, float timeSeconds) {
    const float clear[4] = {kFogColor.x, kFogColor.y, kFogColor.z, 1.0f};
    ctx_->ClearRenderTargetView(rtv_.Get(), clear);
    ctx_->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    ID3D11RenderTargetView* rtv = rtv_.Get();
    ctx_->OMSetRenderTargets(1, &rtv, dsv_.Get());

    D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    ctx_->RSSetViewports(1, &vp);

    float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    float hfov = XMConvertToRadians(cam.fovDeg);
    float vfov = 2.0f * std::atan(std::tan(hfov * 0.5f) / aspect);
    XMVECTOR fwd = XMVectorSet(std::cos(cam.pitch) * std::sin(cam.yaw), std::sin(cam.pitch),
                               std::cos(cam.pitch) * std::cos(cam.yaw), 0);
    XMMATRIX view = XMMatrixLookToLH(XMLoadFloat3(&cam.pos), fwd, XMVectorSet(0, 1, 0, 0));
    XMMATRIX proj = XMMatrixPerspectiveFovLH(vfov, aspect, 0.05f, 400.0f);

    FrameConstants fc;
    XMStoreFloat4x4(&fc.viewProj, XMMatrixTranspose(view * proj));
    XMStoreFloat4x4(&viewProj_, view * proj);
    eye_ = cam.pos;
    fc.camPos = {cam.pos.x, cam.pos.y, cam.pos.z, timeSeconds};
    XMStoreFloat4(&fc.lightDir, XMVector3Normalize(XMVectorSet(-0.55f, -0.62f, 0.56f, 0)));
    fc.fog = kFogColor;

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ctx_->Map(frameCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, &fc, sizeof(fc));
        ctx_->Unmap(frameCB_.Get(), 0);
    }
}

void Renderer::drawBoxes(const std::vector<BoxInstance>& boxes) {
    if (boxes.empty()) return;
    auto count = static_cast<UINT>(boxes.size());
    if (count > instanceCapacity_) {
        instanceCapacity_ = count * 2;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = instanceCapacity_ * sizeof(GpuInstance);
        instanceVB_.Reset();
        if (FAILED(device_->CreateBuffer(&bd, nullptr, &instanceVB_))) {
            instanceCapacity_ = 0;
            return;
        }
    }

    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx_->Map(instanceVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    auto* dst = static_cast<GpuInstance*>(m.pData);
    for (const BoxInstance& b : boxes) {
        dst->centerGlow = {b.center.x, b.center.y, b.center.z, b.glow};
        dst->size = {b.size.x, b.size.y, b.size.z, 0};
        dst->color = b.color;
        ++dst;
    }
    ctx_->Unmap(instanceVB_.Get(), 0);

    ID3D11Buffer* vbs[2] = {cubeVB_.Get(), instanceVB_.Get()};
    UINT strides[2] = {sizeof(Vertex), sizeof(GpuInstance)};
    UINT offsets[2] = {0, 0};
    ctx_->IASetVertexBuffers(0, 2, vbs, strides, offsets);
    ctx_->IASetIndexBuffer(cubeIB_.Get(), DXGI_FORMAT_R16_UINT, 0);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->IASetInputLayout(worldLayout_.Get());
    ctx_->VSSetShader(worldVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(worldPS_.Get(), nullptr, 0);
    ID3D11Buffer* cb = frameCB_.Get();
    ctx_->VSSetConstantBuffers(0, 1, &cb);
    ctx_->PSSetConstantBuffers(0, 1, &cb);
    ctx_->RSSetState(raster_.Get());
    ctx_->OMSetDepthStencilState(depthState_.Get(), 0);
    ctx_->DrawIndexedInstanced(36, count, 0, 0, 0);
}

void Renderer::beginUI() {
    ID3D11RenderTargetView* rtv = uiRtv_.Get();
    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
}

bool Renderer::saveScreenshot(const std::wstring& path) {
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC desc;
    back->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device_->CreateTexture2D(&desc, nullptr, &staging))) return false;
    ctx_->CopyResource(staging.Get(), back.Get());

    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;

    bool ok = false;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(desc.Width, desc.Height))) {
        // The PNG encoder takes BGRA; the back buffer is RGBA, so swap red and blue.
        std::vector<BYTE> pixels(static_cast<size_t>(desc.Width) * desc.Height * 4);
        for (UINT y = 0; y < desc.Height; ++y) {
            const BYTE* src = static_cast<const BYTE*>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
            BYTE* dst = pixels.data() + static_cast<size_t>(y) * desc.Width * 4;
            for (UINT x = 0; x < desc.Width; ++x) {
                dst[x * 4 + 0] = src[x * 4 + 2];
                dst[x * 4 + 1] = src[x * 4 + 1];
                dst[x * 4 + 2] = src[x * 4 + 0];
                dst[x * 4 + 3] = 255;
            }
        }
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        frame->SetPixelFormat(&fmt);
        const UINT stride = desc.Width * 4;
        ok = IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA) &&
             SUCCEEDED(frame->WritePixels(desc.Height, stride, stride * desc.Height, pixels.data())) &&
             SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    }
    ctx_->Unmap(staging.Get(), 0);
    logf("Screenshot %s", ok ? "saved" : "failed");
    return ok;
}

void Renderer::clearDepth() {
    if (dsv_) ctx_->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
}

void Renderer::endFrame() {
    UINT interval = vsync_ ? 1 : 0;
    UINT flags = (!vsync_ && tearingSupported_) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    swap_->Present(interval, flags);
}

} // namespace at
