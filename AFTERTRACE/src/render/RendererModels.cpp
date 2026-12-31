// Model upload and drawing (glTF meshes, GPU skinning, textures, holograms).

#include "asset/Animation.h"
#include "core/Log.h"
#include "render/Renderer.h"
#include "render/Cull.h"
#include "render/Shaders.h"

#include <wincodec.h>

#include <cstring>
#include <iterator>

using namespace DirectX;

namespace at {

namespace {

struct ObjectConstants {
    XMFLOAT4X4 world;
    XMFLOAT4 color;
    XMFLOAT4 params;
};

} // namespace

bool Renderer::createModelPipeline() {
    auto vs = compileShader(shaders::kMesh, sizeof(shaders::kMesh) - 1, "VSMain", "vs_5_0");
    auto ps = compileShader(shaders::kMesh, sizeof(shaders::kMesh) - 1, "PSMain", "ps_5_0");
    auto hs = compileShader(shaders::kMesh, sizeof(shaders::kMesh) - 1, "HoloMain", "ps_5_0");
    if (!vs || !ps || !hs) return false;
    device_->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &meshVS_);
    device_->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &meshPS_);
    device_->CreatePixelShader(hs->GetBufferPointer(), hs->GetBufferSize(), nullptr, &holoPS_);

    static_assert(sizeof(MeshVertex) == 56, "MeshVertex layout must match the input layout");
    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device_->CreateInputLayout(layout, static_cast<UINT>(std::size(layout)), vs->GetBufferPointer(),
                                          vs->GetBufferSize(), &meshLayout_)))
        return false;

    D3D11_BUFFER_DESC cb{};
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cb.ByteWidth = sizeof(ObjectConstants);
    device_->CreateBuffer(&cb, nullptr, &objectCB_);
    cb.ByteWidth = sizeof(XMFLOAT4X4) * kMaxBones;
    device_->CreateBuffer(&cb, nullptr, &bonesCB_);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&sd, &sampler_);

    // 1x1 white fallback texture
    const uint32_t px = 0xFFFFFFFF;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{&px, 4, 4};
    ComPtr<ID3D11Texture2D> tex;
    if (SUCCEEDED(device_->CreateTexture2D(&td, &init, &tex))) device_->CreateShaderResourceView(tex.Get(), nullptr, &whiteTex_);
    return objectCB_ && bonesCB_ && sampler_ && whiteTex_;
}

Renderer::DecodedImage Renderer::decodeImage(const ImageData& image) {
    if (image.bytes.empty()) return {};
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return {};
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(image.bytes.data()), static_cast<DWORD>(image.bytes.size()))) ||
        FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)))
        return {};
    UINT w = 0, h = 0;
    conv->GetSize(&w, &h);
    if (!w || !h || w > 8192 || h > 8192) return {};
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data()))) return {};
    return {w, h, std::move(pixels)};
}

ComPtr<ID3D11ShaderResourceView> Renderer::createTexture(const DecodedImage& image) {
    if (image.w == 0) return nullptr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = image.w;
    td.Height = image.h;
    td.MipLevels = 0;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &tex)) || FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, &srv)))
        return nullptr;
    ctx_->UpdateSubresource(tex.Get(), 0, nullptr, image.pixels.data(), image.w * 4, 0);
    ctx_->GenerateMips(srv.Get());
    return srv;
}

struct Renderer::PreparedModel {
    GpuModel gpu;
    std::vector<DecodedImage> images;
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
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.ByteWidth = static_cast<UINT>(m.vertices.size() * sizeof(MeshVertex));
            D3D11_SUBRESOURCE_DATA vd{m.vertices.data(), 0, 0};
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            if (FAILED(device_->CreateBuffer(&bd, &vd, &gm.vb))) return nullptr;
            bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
            bd.ByteWidth = static_cast<UINT>(m.indices.size() * sizeof(uint32_t));
            D3D11_SUBRESOURCE_DATA id{m.indices.data(), 0, 0};
            if (FAILED(device_->CreateBuffer(&bd, &id, &gm.ib))) return nullptr;
        }
        g.meshes.push_back(std::move(gm));
    }
    g.nodes = model.nodes;
    g.materials = model.materials;
    for (const ImageData& img : model.images) out->images.push_back(decodeImage(img));
    Pose rest;
    restPose(model, rest);
    globalMatrices(model, rest, g.restGlobals);
    return out;
}

int Renderer::finishModel(PreparedModel& prepared) {
    for (const DecodedImage& img : prepared.images) prepared.gpu.textures.push_back(createTexture(img));
    prepared.images.clear();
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

    ctx_->IASetInputLayout(meshLayout_.Get());
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(meshVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(holo ? holoPS_.Get() : meshPS_.Get(), nullptr, 0);
    ID3D11Buffer* cbs[3] = {frameCB_.Get(), objectCB_.Get(), bonesCB_.Get()};
    ctx_->VSSetConstantBuffers(0, 3, cbs);
    ctx_->PSSetConstantBuffers(0, 2, cbs);
    ID3D11SamplerState* smp = sampler_.Get();
    ctx_->PSSetSamplers(0, 1, &smp);
    ctx_->RSSetState(raster_.Get());
    const float factor[4] = {0, 0, 0, 0};
    if (holo) {
        ctx_->OMSetBlendState(additive_.Get(), factor, 0xFFFFFFFF);
        ctx_->OMSetDepthStencilState(style.depthTest ? fxDepthTest_.Get() : fxNoDepth_.Get(), 0);
    } else {
        ctx_->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
        ctx_->OMSetDepthStencilState(depthState_.Get(), 0);
    }

    if (!skin.empty()) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(ctx_->Map(bonesCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, skin.data(), std::min<size_t>(skin.size(), kMaxBones) * sizeof(XMFLOAT4X4));
            ctx_->Unmap(bonesCB_.Get(), 0);
        }
    }

    const SceneView view(viewProj_, eye_);
    const XMMATRIX worldM = XMLoadFloat4x4(&world);
    for (size_t ni = 0; ni < g.nodes.size(); ++ni) {
        const ModelNode& node = g.nodes[ni];
        if (node.mesh < 0 || static_cast<size_t>(node.mesh) >= g.meshes.size()) continue;
        if (node.mesh < 32 && (style.hiddenMeshes >> node.mesh) & 1u) continue;
        const GpuMesh& mesh = g.meshes[static_cast<size_t>(node.mesh)];
        if (!mesh.vb) continue;
        const bool skinned = mesh.skinned && node.skin >= 0 && !skin.empty();
        XMMATRIX objWorld = worldM;
        if (!skinned && ni < nodeGlobals.size()) objWorld = XMLoadFloat4x4(&nodeGlobals[ni]) * worldM;

        UINT stride = sizeof(MeshVertex), offset = 0;
        ID3D11Buffer* vb = mesh.vb.Get();
        ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx_->IASetIndexBuffer(mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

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
            ID3D11ShaderResourceView* srv = whiteTex_.Get();
            bool hasTex = false;
            if (!holo && mat && mat->image >= 0 && static_cast<size_t>(mat->image) < g.textures.size() &&
                g.textures[static_cast<size_t>(mat->image)]) {
                srv = g.textures[static_cast<size_t>(mat->image)].Get();
                hasTex = true;
            }
            ObjectConstants oc;
            XMStoreFloat4x4(&oc.world, objWorld);
            if (holo) {
                oc.color = style.tint;
            } else {
                XMFLOAT4 base = mat ? mat->baseColor : XMFLOAT4{1, 1, 1, 1};
                oc.color = {base.x * style.tint.x, base.y * style.tint.y, base.z * style.tint.z, base.w * style.tint.w};
            }
            oc.params = {skinned ? 1.0f : 0.0f, style.pattern, std::max(style.emissive, mat && !holo ? mat->emissive : 0.0f),
                         hasTex ? 1.0f : 0.0f};
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(ctx_->Map(objectCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
            std::memcpy(m.pData, &oc, sizeof(oc));
            ctx_->Unmap(objectCB_.Get(), 0);
            ctx_->PSSetShaderResources(0, 1, &srv);
            ctx_->DrawIndexed(count, p.firstIndex, 0);
        }
    }
    ctx_->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
    ctx_->OMSetDepthStencilState(depthState_.Get(), 0);
}

} // namespace at
