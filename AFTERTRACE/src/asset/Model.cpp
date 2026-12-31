#include "asset/Model.h"
#include "core/Paths.h"

#include "core/Json.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>

using namespace DirectX;

namespace at {

XMMATRIX Transform::matrix() const {
    return XMMatrixScaling(s.x, s.y, s.z) * XMMatrixRotationQuaternion(XMLoadFloat4(&r)) *
           XMMatrixTranslation(t.x, t.y, t.z);
}

int ModelData::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name) return static_cast<int>(i);
    return -1;
}

int ModelData::findClip(const std::string& name) const {
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].name == name) return static_cast<int>(i);
    return -1;
}

namespace {

// ---- glTF right-handed -> game left-handed: mirror X.
XMFLOAT3 mirrorPos(XMFLOAT3 p) { return {-p.x, p.y, p.z}; }
XMFLOAT4 mirrorQuat(XMFLOAT4 q) { return {q.x, -q.y, -q.z, q.w}; }
void mirrorMatrix(XMFLOAT4X4& m) {
    // F * M * F with F = diag(-1, 1, 1, 1): negate entries where exactly one index is x (0).
    for (int i = 1; i < 4; ++i) {
        m.m[0][i] = -m.m[0][i];
        m.m[i][0] = -m.m[i][0];
    }
}

bool readFile(const std::wstring& path, std::vector<uint8_t>& out) {
    std::ifstream f(filePath(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    out.resize(static_cast<size_t>(f.tellg()));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(f);
}

bool base64Decode(std::string_view in, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    out.clear();
    out.reserve(in.size() * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ') continue;
        int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

std::wstring dirOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash + 1);
}

std::wstring widenUtf8(const std::string& s) {
    std::wstring w;
    for (char c : s) w += static_cast<wchar_t>(static_cast<unsigned char>(c));  // URIs in packs are ASCII
    return w;
}

std::string percentDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else out += s[i];
    }
    return out;
}

class Loader {
public:
    Loader(ModelData& out, std::string& error) : out_(out), error_(error) {}

    bool load(const std::wstring& path) {
        std::vector<uint8_t> file;
        if (!readFile(path, file)) return fail("cannot read file");
        baseDir_ = dirOf(path);
        std::string_view jsonText;
        if (file.size() >= 12 && std::memcmp(file.data(), "glTF", 4) == 0) {
            size_t off = 12;
            while (off + 8 <= file.size()) {
                uint32_t len, type;
                std::memcpy(&len, &file[off], 4);
                std::memcpy(&type, &file[off + 4], 4);
                off += 8;
                if (off + len > file.size()) return fail("truncated GLB chunk");
                if (type == 0x4E4F534A) jsonText = std::string_view(reinterpret_cast<const char*>(&file[off]), len);
                else if (type == 0x004E4942) glbBin_.assign(file.begin() + static_cast<ptrdiff_t>(off), file.begin() + static_cast<ptrdiff_t>(off + len));
                off += (len + 3) & ~3u;
            }
        } else {
            jsonText = std::string_view(reinterpret_cast<const char*>(file.data()), file.size());
        }
        std::string jerr;
        if (!Json::parse(jsonText, doc_, &jerr)) return fail(("JSON: " + jerr).c_str());
        return loadBuffers() && loadNodes() && loadMaterials() && loadMeshes() && loadSkins() && loadAnimations();
    }

private:
    bool fail(const char* what) {
        if (error_.empty()) error_ = what;
        return false;
    }

    bool loadUri(const std::string& uri, std::vector<uint8_t>& out) {
        if (uri.rfind("data:", 0) == 0) {
            size_t comma = uri.find(',');
            if (comma == std::string::npos || uri.find(";base64") > comma) return fail("unsupported data URI");
            return base64Decode(std::string_view(uri).substr(comma + 1), out) || fail("bad base64");
        }
        std::string rel = percentDecode(uri);
        if (rel.find("..") != std::string::npos || rel.find(':') != std::string::npos) return fail("external URI outside the model folder");
        return readFile(baseDir_ + widenUtf8(rel), out) || fail(("missing file " + rel).c_str());
    }

    bool loadBuffers() {
        const Json& buffers = doc_["buffers"];
        for (size_t i = 0; i < buffers.size(); ++i) {
            const Json& b = buffers[i];
            buffers_.emplace_back();
            if (b.has("uri")) {
                if (!loadUri(b["uri"].str(), buffers_.back())) return false;
            } else {
                buffers_.back() = glbBin_;  // GLB embedded buffer
            }
        }
        return true;
    }

    // Accessor reading ---------------------------------------------------
    struct View {
        const uint8_t* data = nullptr;
        size_t count = 0, comps = 0, stride = 0, compSize = 0;
        int compType = 0;
        bool normalized = false;
    };

    static size_t compCount(const std::string& type) {
        if (type == "SCALAR") return 1;
        if (type == "VEC2") return 2;
        if (type == "VEC3") return 3;
        if (type == "VEC4") return 4;
        if (type == "MAT4") return 16;
        return 0;
    }

    bool view(int accessorIndex, View& v) {
        const Json& a = doc_["accessors"][static_cast<size_t>(accessorIndex)];
        if (!a.isObject()) return fail("bad accessor index");
        v.count = static_cast<size_t>(a["count"].integer());
        v.comps = compCount(a["type"].str());
        v.compType = a["componentType"].integer();
        v.normalized = a["normalized"].boolean();
        switch (v.compType) {
        case 5120: case 5121: v.compSize = 1; break;
        case 5122: case 5123: v.compSize = 2; break;
        case 5125: case 5126: v.compSize = 4; break;
        default: return fail("bad component type");
        }
        if (!v.comps) return fail("bad accessor type");
        if (!a.has("bufferView")) return fail("sparse/empty accessors are not supported");
        const Json& bv = doc_["bufferViews"][static_cast<size_t>(a["bufferView"].integer())];
        size_t buf = static_cast<size_t>(bv["buffer"].integer());
        if (buf >= buffers_.size()) return fail("bad buffer index");
        size_t offset = static_cast<size_t>(bv["byteOffset"].integer()) + static_cast<size_t>(a["byteOffset"].integer());
        size_t elem = v.comps * v.compSize;
        v.stride = bv.has("byteStride") ? static_cast<size_t>(bv["byteStride"].integer()) : elem;
        if (v.count && offset + v.stride * (v.count - 1) + elem > buffers_[buf].size()) return fail("accessor out of range");
        v.data = buffers_[buf].data() + offset;
        return true;
    }

    float component(const View& v, size_t i, size_t c) const {
        const uint8_t* p = v.data + i * v.stride + c * v.compSize;
        switch (v.compType) {
        case 5126: { float f; std::memcpy(&f, p, 4); return f; }
        case 5121: return v.normalized ? *p / 255.0f : *p;
        case 5120: { int8_t x = static_cast<int8_t>(*p); return v.normalized ? std::max(x / 127.0f, -1.0f) : x; }
        case 5123: { uint16_t x; std::memcpy(&x, p, 2); return v.normalized ? x / 65535.0f : x; }
        case 5122: { int16_t x; std::memcpy(&x, p, 2); return v.normalized ? std::max(x / 32767.0f, -1.0f) : x; }
        case 5125: { uint32_t x; std::memcpy(&x, p, 4); return static_cast<float>(x); }
        }
        return 0;
    }
    uint32_t uinteger(const View& v, size_t i, size_t c) const {
        const uint8_t* p = v.data + i * v.stride + c * v.compSize;
        switch (v.compSize) {
        case 1: return *p;
        case 2: { uint16_t x; std::memcpy(&x, p, 2); return x; }
        default: { uint32_t x; std::memcpy(&x, p, 4); return x; }
        }
    }

    bool floats(int accessor, size_t wantComps, std::vector<float>& out) {
        View v;
        if (!view(accessor, v)) return false;
        if (v.comps != wantComps) return fail("unexpected accessor size");
        out.resize(v.count * v.comps);
        for (size_t i = 0; i < v.count; ++i)
            for (size_t c = 0; c < v.comps; ++c) out[i * v.comps + c] = component(v, i, c);
        return true;
    }

    static Transform readTransform(const Json& n, bool& hasMatrix, XMFLOAT4X4& matrix) {
        Transform t;
        hasMatrix = n.has("matrix");
        if (hasMatrix) {
            for (int i = 0; i < 16; ++i) (&matrix._11)[i] = n["matrix"][static_cast<size_t>(i)].f();
            return t;
        }
        if (n.has("translation")) t.t = {n["translation"][0].f(), n["translation"][1].f(), n["translation"][2].f()};
        if (n.has("rotation"))
            t.r = {n["rotation"][0].f(), n["rotation"][1].f(), n["rotation"][2].f(), n["rotation"][3].f(1)};
        if (n.has("scale")) t.s = {n["scale"][0].f(1), n["scale"][1].f(1), n["scale"][2].f(1)};
        return t;
    }

    // Nodes, reordered so parents come before children ------------------
    bool loadNodes() {
        const Json& nodes = doc_["nodes"];
        const size_t n = nodes.size();
        std::vector<int> parent(n, -1);
        for (size_t i = 0; i < n; ++i)
            for (const Json& c : nodes[i]["children"].items()) {
                size_t ci = static_cast<size_t>(c.integer());
                if (ci >= n || parent[ci] != -1) return fail("bad node hierarchy");
                parent[ci] = static_cast<int>(i);
            }
        remap_.assign(n, -1);
        std::function<void(size_t, int)> visit = [&](size_t i, int newParent) {
            int idx = static_cast<int>(out_.nodes.size());
            remap_[i] = idx;
            const Json& src = nodes[i];
            ModelNode node;
            node.name = src["name"].str();
            node.parent = newParent;
            bool hasMatrix;
            XMFLOAT4X4 m;
            node.local = readTransform(src, hasMatrix, m);
            if (hasMatrix) {
                XMVECTOR s, r, t;
                if (XMMatrixDecompose(&s, &r, &t, XMLoadFloat4x4(&m))) {
                    XMStoreFloat3(&node.local.s, s);
                    XMStoreFloat4(&node.local.r, r);
                    XMStoreFloat3(&node.local.t, t);
                }
            }
            node.local.t = mirrorPos(node.local.t);
            node.local.r = mirrorQuat(node.local.r);
            node.mesh = src.has("mesh") ? src["mesh"].integer() : -1;
            node.skin = src.has("skin") ? src["skin"].integer() : -1;
            out_.nodes.push_back(node);
            for (const Json& c : src["children"].items()) visit(static_cast<size_t>(c.integer()), idx);
        };
        for (size_t i = 0; i < n; ++i)
            if (parent[i] == -1) visit(i, -1);
        return true;
    }

    bool loadMaterials() {
        for (const Json& m : doc_["materials"].items()) {
            Material mat;
            mat.name = m["name"].str();
            const Json& pbr = m["pbrMetallicRoughness"];
            if (pbr.has("baseColorFactor"))
                mat.baseColor = {pbr["baseColorFactor"][0].f(1), pbr["baseColorFactor"][1].f(1),
                                 pbr["baseColorFactor"][2].f(1), pbr["baseColorFactor"][3].f(1)};
            if (pbr.has("baseColorTexture")) {
                const Json& tex = doc_["textures"][static_cast<size_t>(pbr["baseColorTexture"]["index"].integer())];
                if (tex.has("source")) mat.image = tex["source"].integer();
            }
            mat.doubleSided = m["doubleSided"].boolean();
            out_.materials.push_back(mat);
        }
        for (const Json& img : doc_["images"].items()) {
            ImageData d;
            d.mime = img["mimeType"].str();
            if (img.has("uri")) {
                if (!loadUri(img["uri"].str(), d.bytes)) {
                    error_.clear();  // a missing texture is not fatal
                    d.bytes.clear();
                }
            } else if (img.has("bufferView")) {
                const Json& bv = doc_["bufferViews"][static_cast<size_t>(img["bufferView"].integer())];
                size_t buf = static_cast<size_t>(bv["buffer"].integer());
                size_t off = static_cast<size_t>(bv["byteOffset"].integer()), len = static_cast<size_t>(bv["byteLength"].integer());
                if (buf < buffers_.size() && off + len <= buffers_[buf].size())
                    d.bytes.assign(buffers_[buf].begin() + static_cast<ptrdiff_t>(off), buffers_[buf].begin() + static_cast<ptrdiff_t>(off + len));
            }
            out_.images.push_back(std::move(d));
        }
        return true;
    }

    bool loadMeshes() {
        bool haveBounds = false;
        XMFLOAT3 mn{0, 0, 0}, mx{0, 0, 0};
        const Json& meshes = doc_["meshes"];
        for (size_t mi = 0; mi < meshes.size(); ++mi) {
            const Json& m = meshes[mi];
            MeshData mesh;
            mesh.name = m["name"].str();
            for (const Json& p : m["primitives"].items()) {
                if (p.has("mode") && p["mode"].integer() != 4) continue;  // triangles only
                const Json& attr = p["attributes"];
                if (!attr.has("POSITION")) continue;
                std::vector<float> pos, nrm, uv, col, wts;
                if (!floats(attr["POSITION"].integer(), 3, pos)) return false;
                const size_t count = pos.size() / 3;
                if (attr.has("NORMAL") && !floats(attr["NORMAL"].integer(), 3, nrm)) return false;
                if (attr.has("TEXCOORD_0") && !floats(attr["TEXCOORD_0"].integer(), 2, uv)) return false;
                size_t colComps = 0;
                if (attr.has("COLOR_0")) {
                    View cv;
                    if (!view(attr["COLOR_0"].integer(), cv)) return false;
                    colComps = cv.comps;
                    if (!floats(attr["COLOR_0"].integer(), colComps, col)) return false;
                }
                View jv;
                bool skinned = attr.has("JOINTS_0") && attr.has("WEIGHTS_0");
                if (skinned) {
                    if (!view(attr["JOINTS_0"].integer(), jv) || jv.comps != 4 || jv.count != count) return fail("bad joints");
                    if (!floats(attr["WEIGHTS_0"].integer(), 4, wts)) return false;
                    mesh.skinned = true;
                }
                const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
                for (size_t i = 0; i < count; ++i) {
                    MeshVertex v;
                    v.pos = mirrorPos({pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]});
                    v.nrm = nrm.empty() ? XMFLOAT3{0, 1, 0} : mirrorPos({nrm[i * 3], nrm[i * 3 + 1], nrm[i * 3 + 2]});
                    v.uv = uv.empty() ? XMFLOAT2{0, 0} : XMFLOAT2{uv[i * 2], uv[i * 2 + 1]};
                    if (colComps >= 3) {
                        auto c8 = [](float f) { return static_cast<uint32_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
                        float a = colComps == 4 ? col[i * 4 + 3] : 1.0f;
                        v.color = c8(col[i * colComps]) | (c8(col[i * colComps + 1]) << 8) | (c8(col[i * colComps + 2]) << 16) | (c8(a) << 24);
                    }
                    if (skinned) {
                        float sum = 0;
                        for (int k = 0; k < 4; ++k) {
                            uint32_t j = uinteger(jv, i, static_cast<size_t>(k));
                            if (j >= kMaxBones) return fail("too many bones");
                            v.joints[k] = static_cast<uint8_t>(j);
                            sum += wts[i * 4 + static_cast<size_t>(k)];
                        }
                        float inv = sum > 1e-6f ? 1.0f / sum : 0.0f;
                        v.weights = {wts[i * 4] * inv, wts[i * 4 + 1] * inv, wts[i * 4 + 2] * inv, wts[i * 4 + 3] * inv};
                    }
                    if (!haveBounds) { mn = mx = v.pos; haveBounds = true; }
                    mn = {std::min(mn.x, v.pos.x), std::min(mn.y, v.pos.y), std::min(mn.z, v.pos.z)};
                    mx = {std::max(mx.x, v.pos.x), std::max(mx.y, v.pos.y), std::max(mx.z, v.pos.z)};
                    mesh.vertices.push_back(v);
                }
                Primitive prim;
                prim.firstIndex = static_cast<uint32_t>(mesh.indices.size());
                prim.material = p.has("material") ? p["material"].integer() : -1;
                if (p.has("indices")) {
                    View iv;
                    if (!view(p["indices"].integer(), iv)) return false;
                    for (size_t i = 0; i + 2 < iv.count; i += 3) {
                        uint32_t a = uinteger(iv, i, 0), b = uinteger(iv, i + 1, 0), c = uinteger(iv, i + 2, 0);
                        if (a >= count || b >= count || c >= count) return fail("index out of range");
                        // Mirroring flips the winding: swap b and c.
                        mesh.indices.insert(mesh.indices.end(), {base + a, base + c, base + b});
                    }
                } else {
                    for (uint32_t i = 0; i + 2 < count; i += 3) mesh.indices.insert(mesh.indices.end(), {base + i, base + i + 2, base + i + 1});
                }
                prim.indexCount = static_cast<uint32_t>(mesh.indices.size()) - prim.firstIndex;
                mesh.primitives.push_back(prim);
            }
            out_.meshes.push_back(std::move(mesh));
        }
        out_.boundsMin = mn;
        out_.boundsMax = mx;
        return true;
    }

    bool loadSkins() {
        for (const Json& s : doc_["skins"].items()) {
            Skin skin;
            for (const Json& j : s["joints"].items()) {
                size_t ji = static_cast<size_t>(j.integer());
                if (ji >= remap_.size()) return fail("bad joint");
                skin.joints.push_back(remap_[ji]);
            }
            if (skin.joints.size() > kMaxBones) return fail("too many bones");
            if (s.has("inverseBindMatrices")) {
                std::vector<float> m;
                if (!floats(s["inverseBindMatrices"].integer(), 16, m)) return false;
                if (m.size() / 16 != skin.joints.size()) return fail("inverse bind count mismatch");
                for (size_t i = 0; i < skin.joints.size(); ++i) {
                    XMFLOAT4X4 x;
                    std::memcpy(&x, &m[i * 16], sizeof(x));  // column-major glTF == row-vector DirectXMath
                    mirrorMatrix(x);
                    skin.inverseBind.push_back(x);
                }
            } else {
                XMFLOAT4X4 id;
                XMStoreFloat4x4(&id, XMMatrixIdentity());
                skin.inverseBind.assign(skin.joints.size(), id);
            }
            out_.skins.push_back(std::move(skin));
        }
        return true;
    }

    bool loadAnimations() {
        for (const Json& a : doc_["animations"].items()) {
            AnimClip clip;
            clip.name = a["name"].str();
            const Json& samplers = a["samplers"];
            for (const Json& ch : a["channels"].items()) {
                const Json& target = ch["target"];
                if (!target.has("node")) continue;
                size_t node = static_cast<size_t>(target["node"].integer());
                if (node >= remap_.size()) return fail("bad animation node");
                const std::string& path = target["path"].str();
                AnimTrack track;
                track.node = remap_[node];
                size_t comps;
                if (path == "translation") { track.path = AnimTrack::Translation; comps = 3; }
                else if (path == "rotation") { track.path = AnimTrack::Rotation; comps = 4; }
                else if (path == "scale") { track.path = AnimTrack::Scale; comps = 3; }
                else continue;  // morph weights unsupported
                const Json& smp = samplers[static_cast<size_t>(ch["sampler"].integer())];
                const std::string& interp = smp["interpolation"].str();
                track.step = interp == "STEP";
                const bool cubic = interp == "CUBICSPLINE";
                std::vector<float> vals;
                if (!floats(smp["input"].integer(), 1, track.times)) return false;
                if (!floats(smp["output"].integer(), comps, vals)) return false;
                const size_t keys = track.times.size();
                const size_t stride = cubic ? 3 : 1;  // cubic: in-tangent, value, out-tangent
                if (vals.size() < keys * stride * comps) return fail("animation output too short");
                for (size_t k = 0; k < keys; ++k) {
                    const float* v = &vals[(k * stride + (cubic ? 1 : 0)) * comps];
                    XMFLOAT4 x{v[0], v[1], v[2], comps == 4 ? v[3] : 0.0f};
                    if (track.path == AnimTrack::Translation) x = {-x.x, x.y, x.z, 0};
                    else if (track.path == AnimTrack::Rotation) x = mirrorQuat(x);
                    track.values.push_back(x);
                }
                if (!track.times.empty()) clip.duration = std::max(clip.duration, track.times.back());
                clip.tracks.push_back(std::move(track));
            }
            out_.clips.push_back(std::move(clip));
        }
        return true;
    }

    ModelData& out_;
    std::string& error_;
    Json doc_;
    std::wstring baseDir_;
    std::vector<uint8_t> glbBin_;
    std::vector<std::vector<uint8_t>> buffers_;
    std::vector<int> remap_;
};

} // namespace

bool loadGltf(const std::wstring& path, ModelData& out, std::string& error) {
    out = ModelData{};
    error.clear();
    Loader loader(out, error);
    if (!loader.load(path)) {
        if (error.empty()) error = "unknown error";
        return false;
    }
    return true;
}

} // namespace at
