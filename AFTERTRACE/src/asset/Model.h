#pragma once
// Model data loaded from glTF 2.0 (.gltf with embedded/external buffers, or .glb).
// Everything is converted from glTF's right-handed space to the game's left-handed space
// (x is mirrored), so a model that faces +Z in its file faces +Z (yaw 0) in the game.
// Matrices use DirectXMath's row-vector convention: v' = v * M.

#include <DirectXMath.h>

#include <cstdint>
#include <string>
#include <vector>

namespace at {

constexpr int kMaxBones = 128;

struct Transform {
    DirectX::XMFLOAT3 t{0, 0, 0};
    DirectX::XMFLOAT4 r{0, 0, 0, 1};  // quaternion x y z w
    DirectX::XMFLOAT3 s{1, 1, 1};
    DirectX::XMMATRIX matrix() const;
};

struct MeshVertex {
    DirectX::XMFLOAT3 pos;
    DirectX::XMFLOAT3 nrm;
    DirectX::XMFLOAT2 uv;
    uint32_t color = 0xFFFFFFFF;  // RGBA8 (vertex colour, linear)
    uint8_t joints[4] = {0, 0, 0, 0};
    DirectX::XMFLOAT4 weights{0, 0, 0, 0};  // unskinned map scenes: w = 2 means xyz is this vertex's colour
};

struct Material {
    std::string name;
    DirectX::XMFLOAT4 baseColor{1, 1, 1, 1};  // linear
    int image = -1;                           // base colour texture
    bool doubleSided = false;
    float emissive = 0;  // glow added on top of lighting (0 = none)
};

struct ImageData {
    std::string mime;
    std::vector<uint8_t> bytes;  // encoded PNG/JPEG
};

struct Primitive {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    int material = -1;
    // Map scenes: the space this part fills, so parts outside the view can be left out.
    bool bounded = false;
    bool coarse = false;  // the simplified version of a part, for when it is far away
    DirectX::XMFLOAT3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};
};

struct MeshData {
    std::string name;
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Primitive> primitives;
    bool skinned = false;
};

struct ModelNode {
    std::string name;
    int parent = -1;
    Transform local;
    int mesh = -1;
    int skin = -1;
};

struct Skin {
    std::vector<int> joints;  // node indices
    std::vector<DirectX::XMFLOAT4X4> inverseBind;
};

struct AnimTrack {
    enum Path : uint8_t { Translation, Rotation, Scale };
    int node = -1;
    Path path = Rotation;
    bool step = false;
    std::vector<float> times;
    std::vector<DirectX::XMFLOAT4> values;  // xyz (+w for rotation)
};

struct AnimClip {
    std::string name;
    float duration = 0;
    std::vector<AnimTrack> tracks;
};

struct ModelData {
    std::vector<ModelNode> nodes;  // parents always come before children
    std::vector<MeshData> meshes;
    std::vector<Material> materials;
    std::vector<ImageData> images;
    std::vector<Skin> skins;
    std::vector<AnimClip> clips;
    DirectX::XMFLOAT3 boundsMin{0, 0, 0}, boundsMax{0, 0, 0};  // bind pose, model space

    int findNode(const std::string& name) const;
    int findClip(const std::string& name) const;
};

bool loadGltf(const std::wstring& path, ModelData& out, std::string& error);

} // namespace at
