#include "game/MapScene.h"

#include "asset/Obj.h"
#include "core/Log.h"
#include "render/Renderer.h"

#include <chrono>
#include <unordered_map>

using namespace DirectX;

namespace at {

bool MapScene::bake(const MapData& map, ModelData& out, std::string& error) {
    if (map.pieces.empty()) {
        error = "no pieces";
        return false;
    }
    std::unordered_map<std::string, ModelData> cache;
    ModelData scene;
    std::unordered_map<std::string, int> matIndex;              // material name -> scene material
    std::vector<std::vector<uint32_t>> indicesByMat;             // per scene material
    MeshData mesh;
    mesh.name = "scene";
    XMFLOAT3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};

    for (const PiecePlacement& p : map.pieces) {
        const PieceKit::Def* def = map.pieceKit.find(p.piece);
        if (!def) continue;
        auto it = cache.find(p.piece);
        if (it == cache.end()) {
            ModelData m;
            std::string err;
            if (!loadObj(map.kitDir + std::wstring(def->file.begin(), def->file.end()), m, err)) {
                logf("Map scene: piece %s failed: %s", p.piece.c_str(), err.c_str());
            }
            it = cache.emplace(p.piece, std::move(m)).first;
        }
        const ModelData& piece = it->second;
        if (piece.meshes.empty()) continue;

        // Scene materials for this piece's materials (merged by name, kit overrides applied).
        std::vector<int> remap(piece.materials.size(), -1);
        for (size_t i = 0; i < piece.materials.size(); ++i) {
            Material m = piece.materials[i];
            auto found = matIndex.find(m.name);
            if (found != matIndex.end()) {
                remap[i] = found->second;
                continue;
            }
            for (const PieceKit::MaterialOverride& o : map.pieceKit.materials)
                if (o.name == m.name) {
                    m.baseColor = {o.color.x, o.color.y, o.color.z, m.baseColor.w};
                    m.emissive = o.emissive;
                }
            if (m.image >= 0 && static_cast<size_t>(m.image) < piece.images.size()) {
                scene.images.push_back(piece.images[static_cast<size_t>(m.image)]);
                m.image = static_cast<int>(scene.images.size()) - 1;
            } else {
                m.image = -1;
            }
            scene.materials.push_back(m);
            indicesByMat.emplace_back();
            remap[i] = static_cast<int>(scene.materials.size()) - 1;
            matIndex[m.name] = remap[i];
        }

        const XMMATRIX xf = XMMatrixRotationY(XMConvertToRadians(p.yawDeg)) *
                            XMMatrixTranslation(p.pos.x, p.pos.y, p.pos.z);
        const MeshData& src = piece.meshes[0];
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        for (const MeshVertex& v : src.vertices) {
            MeshVertex w = v;
            XMStoreFloat3(&w.pos, XMVector3TransformCoord(XMLoadFloat3(&v.pos), xf));
            XMStoreFloat3(&w.nrm, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.nrm), xf)));
            mn = {std::min(mn.x, w.pos.x), std::min(mn.y, w.pos.y), std::min(mn.z, w.pos.z)};
            mx = {std::max(mx.x, w.pos.x), std::max(mx.y, w.pos.y), std::max(mx.z, w.pos.z)};
            mesh.vertices.push_back(w);
        }
        for (const Primitive& prim : src.primitives) {
            int sm = prim.material >= 0 && static_cast<size_t>(prim.material) < remap.size()
                         ? remap[static_cast<size_t>(prim.material)] : -1;
            if (sm < 0) {  // no material: plain grey
                auto found = matIndex.find("");
                if (found == matIndex.end()) {
                    Material m;
                    m.baseColor = {0.5f, 0.5f, 0.5f, 1};
                    scene.materials.push_back(m);
                    indicesByMat.emplace_back();
                    found = matIndex.emplace("", static_cast<int>(scene.materials.size()) - 1).first;
                }
                sm = found->second;
            }
            std::vector<uint32_t>& dst = indicesByMat[static_cast<size_t>(sm)];
            for (uint32_t k = 0; k < prim.indexCount; ++k) dst.push_back(base + src.indices[prim.firstIndex + k]);
        }
    }
    for (size_t m = 0; m < indicesByMat.size(); ++m) {
        if (indicesByMat[m].empty()) continue;
        Primitive prim;
        prim.firstIndex = static_cast<uint32_t>(mesh.indices.size());
        prim.indexCount = static_cast<uint32_t>(indicesByMat[m].size());
        prim.material = static_cast<int>(m);
        mesh.indices.insert(mesh.indices.end(), indicesByMat[m].begin(), indicesByMat[m].end());
        mesh.primitives.push_back(prim);
    }
    if (mesh.indices.empty()) {
        error = "pieces have no geometry";
        return false;
    }
    scene.meshes.push_back(std::move(mesh));
    ModelNode node;
    node.name = "scene";
    node.mesh = 0;
    scene.nodes.push_back(node);
    scene.boundsMin = mn;
    scene.boundsMax = mx;
    out = std::move(scene);
    return true;
}

std::wstring MapScene::keyOf(const MapData& map) {
    return map.kitDir + std::wstring(map.name.begin(), map.name.end()) + L"#" + std::to_wstring(map.pieces.size());
}

void MapScene::prepare(Renderer& r, const MapData& map) {
    const std::wstring key = keyOf(map);
    if (map.pieces.empty() || built_.count(key) || jobs_.count(key)) return;
    jobs_[key] = std::async(std::launch::async, [&r, map]() -> std::shared_ptr<Renderer::PreparedModel> {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);  // the menus stay smooth
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);    // image decoding
        ModelData scene;
        std::string error;
        std::shared_ptr<Renderer::PreparedModel> out;
        if (bake(map, scene, error)) {
            out = r.prepareModel(scene);
            logf("Map scene: %s: %zu pieces, %zu vertices, %zu triangles, %zu materials", map.name.c_str(),
                 map.pieces.size(), scene.meshes[0].vertices.size(), scene.meshes[0].indices.size() / 3,
                 scene.materials.size());
        } else {
            logf("Map scene: %s", error.c_str());
        }
        if (SUCCEEDED(com)) CoUninitialize();
        return out;
    });
}

bool MapScene::ready(Renderer& r, const MapData& map) {
    prepare(r, map);
    const auto job = jobs_.find(keyOf(map));
    return job == jobs_.end() || job->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void MapScene::waitAll() {
    for (auto& job : jobs_) job.second.wait();
    jobs_.clear();
}

int MapScene::use(Renderer& r, const MapData& map) {
    if (map.pieces.empty()) return -1;
    const std::wstring key = keyOf(map);
    const auto it = built_.find(key);
    if (it != built_.end()) return it->second;
    prepare(r, map);
    const auto prepared = jobs_[key].get();
    jobs_.erase(key);
    return built_[key] = prepared ? r.finishModel(*prepared) : -1;
}

void MapScene::draw(Renderer& r, int handle) {
    if (handle < 0) return;
    XMFLOAT4X4 id;
    XMStoreFloat4x4(&id, XMMatrixIdentity());
    r.drawModelStatic(handle, id, ModelStyle{});
}

} // namespace at
