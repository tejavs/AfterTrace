#pragma once
#include "render/RenderTypes.h"

#include <string>
#include <vector>

namespace at {

struct SpawnPoint {
    DirectX::XMFLOAT3 pos{};
    float yawDeg = 0;
};

// A model piece placed in a map (drawn by the game, collision comes from the piece kit).
struct PiecePlacement {
    std::string piece;
    DirectX::XMFLOAT3 pos{};
    float yawDeg = 0;
};

// Piece kit: assets/models/<kit>/kit.txt (plain text):
//   piece    <name> <file.obj>                         starts a piece definition
//   solid    minx miny minz  maxx maxy maxz            collision box of the last piece, piece space
//                                                      (game space: x already mirrored like the model)
//   material <name> r g b [emissive]                   overrides a material's colour (linear) / glow
struct PieceKit {
    struct Def {
        std::string file;
        std::vector<std::pair<DirectX::XMFLOAT3, DirectX::XMFLOAT3>> solids;  // min, max
    };
    struct MaterialOverride {
        std::string name;
        DirectX::XMFLOAT3 color{1, 1, 1};
        float emissive = 0;
    };
    std::vector<std::pair<std::string, Def>> pieces;
    std::vector<MaterialOverride> materials;
    const Def* find(const std::string& name) const;
};
bool loadPieceKit(const std::wstring& path, PieceKit& out);

// Arena description loaded from assets/maps/*.map (plain text, one entry per line):
//   name  <display name>
//   box   cx cy cz  sx sy sz  r g b  [glow]     visible axis-aligned solid (neon box), centre + full size
//   solid cx cy cz  sx sy sz                    invisible axis-aligned solid (centre + full size)
//   kit   <folder>                              piece kit in assets/models/<folder>/kit.txt
//   piece <name> x y z yawDegrees               kit piece; its solids are rotated (yaw) and added
//   spawn x y z  yawDegrees                      player spawn point (feet position)
//   pickup x y z                                Snare Grenade pick-up (resting on the floor at y), at most 32
struct MapData {
    std::string name;
    std::vector<BoxInstance> boxes;
    std::vector<BoxInstance> solids;  // invisible: 'solid' lines + piece collision
    std::string kit;
    std::wstring kitDir;  // assets/models/<kit>/ (with trailing slash), empty without a kit
    PieceKit pieceKit;
    std::vector<PiecePlacement> pieces;
    std::vector<SpawnPoint> spawns;
    std::vector<DirectX::XMFLOAT3> pickups;

    std::vector<BoxInstance> collisionBoxes() const;  // boxes + solids
};

bool loadMap(const std::wstring& path, MapData& out);
// The bytes that define a map's gameplay (map file + its piece kit), hashed to check that host and
// clients have the same map.
bool readMapBytes(const std::wstring& path, std::string& out);
// Map files in a folder (*.map), sorted by name.
std::vector<std::string> listMaps(const std::wstring& dir);

} // namespace at
