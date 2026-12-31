#include "asset/Obj.h"
#include "core/Paths.h"

#include <cstdlib>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string_view>
#include <unordered_map>

using namespace DirectX;

namespace at {

namespace {

bool readText(const std::wstring& path, std::string& out) {
    std::ifstream f(filePath(path), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

std::wstring dirOf(const std::wstring& path) {
    size_t s = path.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring() : path.substr(0, s + 1);
}

std::wstring widen(std::string_view s) {
    std::wstring w;
    for (char c : s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return w;
}

// Splits on spaces/tabs.
void tokens(std::string_view line, std::vector<std::string_view>& out) {
    out.clear();
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t') ++j;
        if (j > i) out.push_back(line.substr(i, j - i));
        i = j;
    }
}

#ifdef __EMSCRIPTEN__
float toF(std::string_view s) {  // this compiler's library has no from_chars for floats
    char b[40];
    const size_t n = std::min(s.size(), sizeof(b) - 1);
    std::copy_n(s.data(), n, b);
    b[n] = 0;
    return std::strtof(b, nullptr);
}
#else
float toF(std::string_view s) {
    float v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}
#endif

int toI(std::string_view s) {
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

template <typename F>
void forEachLine(const std::string& text, F&& fn) {
    size_t i = 0;
    while (i < text.size()) {
        size_t e = text.find('\n', i);
        if (e == std::string::npos) e = text.size();
        std::string_view line(text.data() + i, e - i);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        fn(line);
        i = e + 1;
    }
}

bool safeRelative(std::string_view rel) {
    return !rel.empty() && rel.find("..") == std::string_view::npos && rel.find(':') == std::string_view::npos &&
           rel.front() != '/' && rel.front() != '\\';
}

void loadMtl(const std::wstring& path, ModelData& model, std::unordered_map<std::string, int>& byName) {
    std::string text;
    if (!readText(path, text)) return;
    const std::wstring dir = dirOf(path);
    std::vector<std::string_view> t;
    int cur = -1;
    forEachLine(text, [&](std::string_view line) {
        tokens(line, t);
        if (t.empty()) return;
        if (t[0] == "newmtl" && t.size() >= 2) {
            std::string name(t[1]);
            auto it = byName.find(name);
            if (it == byName.end()) {
                Material m;
                m.name = name;
                model.materials.push_back(m);
                cur = static_cast<int>(model.materials.size()) - 1;
                byName[name] = cur;
            } else {
                cur = it->second;
            }
        } else if (cur >= 0 && t[0] == "Kd" && t.size() >= 4) {
            XMFLOAT4& c = model.materials[static_cast<size_t>(cur)].baseColor;
            c = {toF(t[1]), toF(t[2]), toF(t[3]), c.w};
        } else if (cur >= 0 && t[0] == "d" && t.size() >= 2) {
            model.materials[static_cast<size_t>(cur)].baseColor.w = toF(t[1]);
        } else if (cur >= 0 && t[0] == "map_Kd" && t.size() >= 2) {
            std::string_view rel = t.back();  // options before the file name are ignored
            if (!safeRelative(rel)) return;
            std::string bytes;
            if (!readText(dir + widen(rel), bytes)) return;
            ImageData img;
            std::string lower(rel);
            std::transform(lower.begin(), lower.end(), lower.begin(), [](char ch) { return (char)tolower(ch); });
            img.mime = lower.size() > 4 && lower.substr(lower.size() - 4) == ".png" ? "image/png" : "image/jpeg";
            img.bytes.assign(bytes.begin(), bytes.end());
            model.images.push_back(std::move(img));
            model.materials[static_cast<size_t>(cur)].image = static_cast<int>(model.images.size()) - 1;
        }
    });
}

struct Corner {
    int v = 0, t = -1, n = -1;
};

int resolve(int idx, size_t count) {
    if (idx > 0) return idx - 1;
    if (idx < 0) return static_cast<int>(count) + idx;
    return -1;
}

} // namespace

bool loadObj(const std::wstring& path, ModelData& out, std::string& error) {
    std::string text;
    if (!readText(path, text)) {
        error = "cannot read file";
        return false;
    }
    ModelData model;
    std::unordered_map<std::string, int> matByName;
    std::vector<XMFLOAT3> pos, nrm;
    std::vector<XMFLOAT2> uv;
    // Triangles per material: corner triples.
    std::vector<std::vector<Corner>> tris;  // indexed by material slot (+1, slot 0 = no material)
    int curMat = -1;
    const std::wstring dir = dirOf(path);
    std::vector<std::string_view> t;
    std::vector<Corner> poly;

    forEachLine(text, [&](std::string_view line) {
        tokens(line, t);
        if (t.empty() || t[0][0] == '#') return;
        if (t[0] == "v" && t.size() >= 4) {
            pos.push_back({-toF(t[1]), toF(t[2]), toF(t[3])});  // mirror X
        } else if (t[0] == "vn" && t.size() >= 4) {
            nrm.push_back({-toF(t[1]), toF(t[2]), toF(t[3])});
        } else if (t[0] == "vt" && t.size() >= 3) {
            uv.push_back({toF(t[1]), 1.0f - toF(t[2])});  // OBJ v goes up, D3D v goes down
        } else if (t[0] == "mtllib" && t.size() >= 2) {
            if (safeRelative(t[1])) loadMtl(dir + widen(t[1]), model, matByName);
        } else if (t[0] == "usemtl" && t.size() >= 2) {
            std::string name(t[1]);
            auto it = matByName.find(name);
            if (it == matByName.end()) {
                Material m;
                m.name = name;
                model.materials.push_back(m);
                curMat = static_cast<int>(model.materials.size()) - 1;
                matByName[name] = curMat;
            } else {
                curMat = it->second;
            }
        } else if (t[0] == "f" && t.size() >= 4) {
            poly.clear();
            for (size_t k = 1; k < t.size(); ++k) {
                std::string_view s = t[k];
                Corner c;
                size_t a = s.find('/');
                c.v = resolve(toI(s.substr(0, a)), pos.size());
                if (a != std::string_view::npos) {
                    size_t b = s.find('/', a + 1);
                    std::string_view st = s.substr(a + 1, b == std::string_view::npos ? std::string_view::npos : b - a - 1);
                    if (!st.empty()) c.t = resolve(toI(st), uv.size());
                    if (b != std::string_view::npos) c.n = resolve(toI(s.substr(b + 1)), nrm.size());
                }
                poly.push_back(c);
            }
            const size_t slot = static_cast<size_t>(curMat + 1);
            if (tris.size() <= slot) tris.resize(slot + 1);
            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                // Mirroring flips the winding: emit (0, k+1, k).
                tris[slot].push_back(poly[0]);
                tris[slot].push_back(poly[k + 1]);
                tris[slot].push_back(poly[k]);
            }
        }
    });

    MeshData mesh;
    mesh.name = "obj";
    std::unordered_map<uint64_t, uint32_t> dedupe;
    XMFLOAT3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
    for (size_t slot = 0; slot < tris.size(); ++slot) {
        const std::vector<Corner>& list = tris[slot];
        if (list.empty()) continue;
        Primitive prim;
        prim.firstIndex = static_cast<uint32_t>(mesh.indices.size());
        prim.material = static_cast<int>(slot) - 1;
        for (size_t k = 0; k + 2 < list.size(); k += 3) {
            const Corner* c3 = &list[k];
            bool ok = true;
            for (int j = 0; j < 3; ++j)
                ok = ok && c3[j].v >= 0 && c3[j].v < static_cast<int>(pos.size());
            if (!ok) continue;
            XMVECTOR p0 = XMLoadFloat3(&pos[c3[0].v]), p1 = XMLoadFloat3(&pos[c3[1].v]), p2 = XMLoadFloat3(&pos[c3[2].v]);
            // Left-handed, clockwise front faces: (p1-p0) x (p2-p0) points out of the front.
            XMFLOAT3 flat;
            XMStoreFloat3(&flat, XMVector3Normalize(XMVector3Cross(p1 - p0, p2 - p0)));
            for (int j = 0; j < 3; ++j) {
                const Corner& c = c3[j];
                const bool hasN = c.n >= 0 && c.n < static_cast<int>(nrm.size());
                const bool hasT = c.t >= 0 && c.t < static_cast<int>(uv.size());
                uint64_t key = hasN ? (static_cast<uint64_t>(c.v) << 42) ^ (static_cast<uint64_t>(c.t + 1) << 21) ^
                                          static_cast<uint64_t>(c.n + 1) ^ (static_cast<uint64_t>(slot) << 60)
                                    : ~0ull;
                auto it = hasN ? dedupe.find(key) : dedupe.end();
                if (it != dedupe.end()) {
                    mesh.indices.push_back(it->second);
                    continue;
                }
                MeshVertex v;
                v.pos = pos[c.v];
                v.nrm = hasN ? nrm[c.n] : flat;
                v.uv = hasT ? uv[c.t] : XMFLOAT2{0, 0};
                const uint32_t idx = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(v);
                mesh.indices.push_back(idx);
                if (hasN) dedupe[key] = idx;
                mn = {std::min(mn.x, v.pos.x), std::min(mn.y, v.pos.y), std::min(mn.z, v.pos.z)};
                mx = {std::max(mx.x, v.pos.x), std::max(mx.y, v.pos.y), std::max(mx.z, v.pos.z)};
            }
        }
        prim.indexCount = static_cast<uint32_t>(mesh.indices.size()) - prim.firstIndex;
        if (prim.indexCount) mesh.primitives.push_back(prim);
    }
    if (mesh.indices.empty()) {
        error = "no faces";
        return false;
    }
    model.meshes.push_back(std::move(mesh));
    ModelNode node;
    node.name = "obj";
    node.mesh = 0;
    model.nodes.push_back(node);
    model.boundsMin = mn;
    model.boundsMax = mx;
    out = std::move(model);
    return true;
}

} // namespace at
