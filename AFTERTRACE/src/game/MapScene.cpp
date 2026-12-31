#include "game/MapScene.h"

#include "asset/Obj.h"
#include "core/Log.h"
#include "render/Renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <unordered_map>

using namespace DirectX;

namespace at {

namespace {

// A piece's plain-coloured part with corners closer than `cell` merged. Empty if that would change its shape much.
std::vector<MeshVertex> simplify(const MeshData& m, const Primitive& prim, float cell) {
    struct Sum {
        XMFLOAT3 p{0, 0, 0};
        float n = 0;
    };
    using Key = std::array<int, 4>;  // place, and which way the surface faces: a thin wall keeps its two sides
    auto keyOf = [&](const MeshVertex& v) {
        const float ax = std::fabs(v.nrm.x), ay = std::fabs(v.nrm.y), az = std::fabs(v.nrm.z);
        const int side = ay >= ax && ay >= az ? (v.nrm.y > 0 ? 0 : 1) : ax >= az ? (v.nrm.x > 0 ? 2 : 3) : (v.nrm.z > 0 ? 4 : 5);
        return Key{static_cast<int>(std::floor(v.pos.x / cell)), static_cast<int>(std::floor(v.pos.y / cell)),
                   static_cast<int>(std::floor(v.pos.z / cell)), side};
    };
    std::map<Key, Sum> cells;
    for (uint32_t k = 0; k < prim.indexCount; ++k) {
        const MeshVertex& v = m.vertices[m.indices[prim.firstIndex + k]];
        const XMFLOAT3& p = v.pos;
        Sum& s = cells[keyOf(v)];
        s.p = {s.p.x + p.x, s.p.y + p.y, s.p.z + p.z};
        s.n += 1;
    }
    auto area2 = [](const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, XMVECTOR& n) {
        n = XMVector3Cross(XMVectorSubtract(XMLoadFloat3(&b), XMLoadFloat3(&a)), XMVectorSubtract(XMLoadFloat3(&c), XMLoadFloat3(&a)));
        return XMVectorGetX(XMVector3Length(n));
    };
    std::vector<MeshVertex> out;
    std::set<std::array<Key, 3>> done;
    float before = 0, after = 0;
    for (uint32_t k = 0; k + 2 < prim.indexCount; k += 3) {
        XMFLOAT3 q[3];
        std::array<Key, 3> keys;
        XMVECTOR n, facing = XMVectorZero();
        for (uint32_t i = 0; i < 3; ++i) {
            const MeshVertex& v = m.vertices[m.indices[prim.firstIndex + k + i]];
            facing = XMVectorAdd(facing, XMLoadFloat3(&v.nrm));
            q[i] = v.pos;
            keys[i] = keyOf(v);
        }
        before += area2(q[0], q[1], q[2], n);
        if (keys[0] == keys[1] || keys[1] == keys[2] || keys[0] == keys[2]) continue;
        for (uint32_t i = 0; i < 3; ++i) {
            const Sum& s = cells[keys[i]];
            q[i] = {s.p.x / s.n, s.p.y / s.n, s.p.z / s.n};
        }
        std::sort(keys.begin(), keys.end());
        const float a = area2(q[0], q[1], q[2], n);
        if (a < 1e-6f || !done.insert(keys).second) continue;
        after += a;
        if (XMVectorGetX(XMVector3Dot(n, facing)) < 0) n = XMVectorNegate(n);
        MeshVertex v;
        XMStoreFloat3(&v.nrm, XMVector3Normalize(n));
        for (const XMFLOAT3& p : q) {
            v.pos = p;
            out.push_back(v);
        }
    }
    if (after < before * 0.6f || after > before * 1.4f || out.size() * 10 > prim.indexCount * 8) out.clear();
    return out;
}

} // namespace

bool MapScene::bake(const MapData& map, ModelData& out, std::string& error) {
    if (map.pieces.empty()) {
        error = "no pieces";
        return false;
    }
    std::unordered_map<std::string, ModelData> cache;
    ModelData scene;
    std::unordered_map<std::string, int> matIndex;              // material name -> scene material
    std::vector<std::vector<uint32_t>> indicesByMat, coarseByMat;  // per scene material: full detail, simplified
    std::unordered_map<std::string, std::vector<std::vector<MeshVertex>>> simple;  // per piece and primitive
    MeshData mesh;
    mesh.name = "scene";
    XMFLOAT3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};

    constexpr float kChunk = 8.0f;
    std::pair<int, int> square{0, 0};
    std::vector<std::pair<int, int>> squareOf;  // per vertex: its piece's square of the map
    for (const PiecePlacement& p : map.pieces) {
        squareOf.resize(mesh.vertices.size(), square);
        square = {static_cast<int>(std::floor(p.pos.x / kChunk)), static_cast<int>(std::floor(p.pos.z / kChunk))};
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
        std::vector<XMFLOAT4> plain(piece.materials.size(), {1, 1, 1, 0});  // w = 2: colour goes into the vertices
        for (size_t i = 0; i < piece.materials.size(); ++i) {
            Material m = piece.materials[i];
            for (const PieceKit::MaterialOverride& o : map.pieceKit.materials)
                if (o.name == m.name) {
                    m.baseColor = {o.color.x, o.color.y, o.color.z, m.baseColor.w};
                    m.emissive = o.emissive;
                }
            const bool textured = m.image >= 0 && static_cast<size_t>(m.image) < piece.images.size();
            if (!textured) {  // plain colours share one material, so the map needs far fewer draw calls
                plain[i] = {m.baseColor.x, m.baseColor.y, m.baseColor.z, 2.0f};
                m.name = "plain glow " + std::to_string(m.emissive);
                m.baseColor = {1, 1, 1, 1};
            }
            if (const auto found = matIndex.find(m.name); found != matIndex.end()) {
                remap[i] = found->second;
                continue;
            }
            if (textured) {
                scene.images.push_back(piece.images[static_cast<size_t>(m.image)]);
                m.image = static_cast<int>(scene.images.size()) - 1;
            } else {
                m.image = -1;
            }
            scene.materials.push_back(m);
            indicesByMat.emplace_back();
            coarseByMat.emplace_back();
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
        auto& simplePiece = simple[p.piece];
        if (simplePiece.empty())
            for (const Primitive& prim : src.primitives) {
                const bool flat = prim.material >= 0 && static_cast<size_t>(prim.material) < plain.size() && plain[static_cast<size_t>(prim.material)].w > 1.5f;
                simplePiece.push_back(flat ? simplify(src, prim, 0.14f) : std::vector<MeshVertex>{});
            }
        std::vector<int> owner(src.vertices.size(), -1);  // the material that set a vertex's colour
        for (size_t pi = 0; pi < src.primitives.size(); ++pi) {
            const Primitive& prim = src.primitives[pi];
            int sm = prim.material >= 0 && static_cast<size_t>(prim.material) < remap.size()
                         ? remap[static_cast<size_t>(prim.material)] : -1;
            if (sm < 0) {  // no material: plain grey
                auto found = matIndex.find("");
                if (found == matIndex.end()) {
                    Material m;
                    m.baseColor = {0.5f, 0.5f, 0.5f, 1};
                    scene.materials.push_back(m);
                    indicesByMat.emplace_back();
                    coarseByMat.emplace_back();
                    found = matIndex.emplace("", static_cast<int>(scene.materials.size()) - 1).first;
                }
                sm = found->second;
            }
            const XMFLOAT4 color = prim.material >= 0 && static_cast<size_t>(prim.material) < plain.size()
                                       ? plain[static_cast<size_t>(prim.material)] : XMFLOAT4{1, 1, 1, 0};
            std::vector<uint32_t>&dst = indicesByMat[static_cast<size_t>(sm)], &distant = coarseByMat[static_cast<size_t>(sm)];
            for (uint32_t k = 0; k < prim.indexCount; ++k) {
                const uint32_t local = src.indices[prim.firstIndex + k];
                uint32_t v = base + local;
                if (owner[local] == -1) {
                    owner[local] = prim.material + 1;
                    mesh.vertices[v].weights = color;
                } else if (owner[local] != prim.material + 1) {  // shared with another colour
                    MeshVertex copy = mesh.vertices[v];
                    copy.weights = color;
                    v = static_cast<uint32_t>(mesh.vertices.size());
                    mesh.vertices.push_back(copy);
                }
                dst.push_back(v);
                if (simplePiece[pi].empty()) distant.push_back(v);
            }
            for (MeshVertex w : simplePiece[pi]) {
                XMStoreFloat3(&w.pos, XMVector3TransformCoord(XMLoadFloat3(&w.pos), xf));
                XMStoreFloat3(&w.nrm, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&w.nrm), xf)));
                w.weights = color;
                distant.push_back(static_cast<uint32_t>(mesh.vertices.size()));
                mesh.vertices.push_back(w);
            }
        }
    }
    // Each material is cut into 8 m squares of the map, so the renderer can skip those outside the view. Whole pieces
    // stay together: thin walls have both sides in one place, and their drawing order decides which one shows.
    squareOf.resize(mesh.vertices.size(), square);
    // One box per square for all its parts: the full and the simplified version must agree on how far away they are.
    std::map<std::pair<int, int>, std::pair<XMFLOAT3, XMFLOAT3>> squares;
    std::vector<std::pair<int, int>> partSquare;  // per primitive
    for (size_t half = 0; half < indicesByMat.size() * 2; ++half) {
        const size_t m = half / 2;
        std::map<std::pair<int, int>, std::vector<uint32_t>> chunks;
        const std::vector<uint32_t>& all = half % 2 ? coarseByMat[m] : indicesByMat[m];
        for (uint32_t i : all) chunks[squareOf[i]].push_back(i);
        for (const auto& [chunk, idx] : chunks) {
            Primitive prim;
            prim.firstIndex = static_cast<uint32_t>(mesh.indices.size());
            prim.indexCount = static_cast<uint32_t>(idx.size());
            prim.material = static_cast<int>(m);
            prim.bounded = true;
            prim.coarse = half % 2 == 1;
            const std::pair<XMFLOAT3, XMFLOAT3> nothing{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
            auto& [boundsMin, boundsMax] = squares.try_emplace(chunk, nothing).first->second;
            partSquare.push_back(chunk);
            for (uint32_t i : idx) {
                const XMFLOAT3& p = mesh.vertices[i].pos;
                boundsMin = {std::min(boundsMin.x, p.x), std::min(boundsMin.y, p.y), std::min(boundsMin.z, p.z)};
                boundsMax = {std::max(boundsMax.x, p.x), std::max(boundsMax.y, p.y), std::max(boundsMax.z, p.z)};
            }
            mesh.indices.insert(mesh.indices.end(), idx.begin(), idx.end());
            mesh.primitives.push_back(prim);
        }
    }
    for (size_t i = 0; i < mesh.primitives.size(); ++i)
        std::tie(mesh.primitives[i].boundsMin, mesh.primitives[i].boundsMax) = squares[partSquare[i]];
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
#ifdef __EMSCRIPTEN__
    // One thread in the browser: the scene is built when use() asks for it.
    jobs_[key] = std::async(std::launch::deferred, [&r, map]() -> std::shared_ptr<Renderer::PreparedModel> {
        ModelData scene;
        std::string error;
        return bake(map, scene, error) ? r.prepareModel(scene) : nullptr;
    });
#else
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
#endif
}

bool MapScene::ready(Renderer& r, const MapData& map) {
    prepare(r, map);
    const auto job = jobs_.find(keyOf(map));
    return job == jobs_.end() || job->second.wait_for(std::chrono::seconds(0)) != std::future_status::timeout;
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
