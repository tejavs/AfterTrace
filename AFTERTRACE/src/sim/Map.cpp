#include "sim/Map.h"
#include "core/Log.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

using namespace DirectX;

namespace at {

namespace {

std::wstring dirOf(const std::wstring& path) {
    size_t s = path.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring() : path.substr(0, s + 1);
}

bool readAll(const std::wstring& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool safeName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s)
        if (!(isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')) return false;
    return s.find("..") == std::string::npos;
}

std::wstring kitDirFor(const std::wstring& mapPath, const std::string& kit) {
    return dirOf(mapPath) + L"..\\models\\" + std::wstring(kit.begin(), kit.end()) + L"\\";
}

// Encloses a piece-space box rotated by yaw and moved to pos.
BoxInstance placeBox(const XMFLOAT3& mn, const XMFLOAT3& mx, const PiecePlacement& p) {
    XMMATRIX m = XMMatrixRotationY(XMConvertToRadians(p.yawDeg)) * XMMatrixTranslation(p.pos.x, p.pos.y, p.pos.z);
    XMVECTOR lo = XMVectorReplicate(1e9f), hi = XMVectorReplicate(-1e9f);
    for (int i = 0; i < 8; ++i) {
        XMVECTOR c = XMVector3Transform(
            XMVectorSet(i & 1 ? mx.x : mn.x, i & 2 ? mx.y : mn.y, i & 4 ? mx.z : mn.z, 1), m);
        lo = XMVectorMin(lo, c);
        hi = XMVectorMax(hi, c);
    }
    // Snap away float noise from the rotation so neighbouring pieces line up exactly.
    lo = XMVectorScale(XMVectorRound(XMVectorScale(lo, 1000.0f)), 0.001f);
    hi = XMVectorScale(XMVectorRound(XMVectorScale(hi, 1000.0f)), 0.001f);
    BoxInstance b;
    XMStoreFloat3(&b.center, XMVectorScale(XMVectorAdd(lo, hi), 0.5f));
    XMStoreFloat3(&b.size, XMVectorSubtract(hi, lo));
    b.glow = 0;
    return b;
}

} // namespace

const PieceKit::Def* PieceKit::find(const std::string& name) const {
    for (const auto& p : pieces)
        if (p.first == name) return &p.second;
    return nullptr;
}

bool loadPieceKit(const std::wstring& path, PieceKit& out) {
    std::ifstream in(path);
    if (!in) {
        logf("Kit: could not open kit file");
        return false;
    }
    PieceKit kit;
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ss(line);
        std::string kind;
        if (!(ss >> kind)) continue;
        if (kind == "piece") {
            std::string name, file;
            ss >> name >> file;
            if (!ss || !safeName(file)) {
                logf("Kit: bad piece on line %d", lineNo);
                continue;
            }
            kit.pieces.push_back({name, PieceKit::Def{file, {}}});
        } else if (kind == "solid") {
            XMFLOAT3 mn, mx;
            ss >> mn.x >> mn.y >> mn.z >> mx.x >> mx.y >> mx.z;
            if (!ss || kit.pieces.empty() || mx.x <= mn.x || mx.y <= mn.y || mx.z <= mn.z) {
                logf("Kit: bad solid on line %d", lineNo);
                continue;
            }
            kit.pieces.back().second.solids.push_back({mn, mx});
        } else if (kind == "material") {
            PieceKit::MaterialOverride m;
            ss >> m.name >> m.color.x >> m.color.y >> m.color.z;
            if (!ss) {
                logf("Kit: bad material on line %d", lineNo);
                continue;
            }
            if (!(ss >> m.emissive)) m.emissive = 0;
            kit.materials.push_back(m);
        } else {
            logf("Kit: unknown entry '%s' on line %d", kind.c_str(), lineNo);
        }
    }
    out = std::move(kit);
    return true;
}

std::vector<BoxInstance> MapData::collisionBoxes() const {
    std::vector<BoxInstance> all = boxes;
    all.insert(all.end(), solids.begin(), solids.end());
    return all;
}

bool readMapBytes(const std::wstring& path, std::string& out) {
    if (!readAll(path, out) || out.empty()) return false;
    std::istringstream ss(out);
    std::string line;
    while (std::getline(ss, line)) {
        std::istringstream ls(line);
        std::string kind, kit;
        if (ls >> kind >> kit && kind == "kit") {
            std::string kitBytes;
            if (!safeName(kit) || !readAll(kitDirFor(path, kit) + L"kit.txt", kitBytes)) return false;
            out += kitBytes;
            break;
        }
    }
    return true;
}

std::vector<std::string> listMaps(const std::wstring& dir) {
    std::vector<std::string> names;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*.map").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return names;
    do {
        std::string n;
        for (const wchar_t* c = fd.cFileName; *c; ++c) n.push_back(*c < 128 ? static_cast<char>(*c) : '_');
        if (safeName(n)) names.push_back(n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end());
    return names;
}

bool loadMap(const std::wstring& path, MapData& out) {
    std::ifstream in(path);
    if (!in) {
        logf("Map: could not open map file");
        return false;
    }
    MapData map;
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ss(line);
        std::string kind;
        if (!(ss >> kind)) continue;

        if (kind == "name") {
            std::getline(ss >> std::ws, map.name);
        } else if (kind == "box") {
            BoxInstance b;
            ss >> b.center.x >> b.center.y >> b.center.z >> b.size.x >> b.size.y >> b.size.z >>
                b.color.x >> b.color.y >> b.color.z;
            if (!ss) {
                logf("Map: bad box on line %d", lineNo);
                continue;
            }
            if (!(ss >> b.glow)) b.glow = 1.0f;
            map.boxes.push_back(b);
        } else if (kind == "solid") {
            BoxInstance b;
            ss >> b.center.x >> b.center.y >> b.center.z >> b.size.x >> b.size.y >> b.size.z;
            if (!ss) {
                logf("Map: bad solid on line %d", lineNo);
                continue;
            }
            b.glow = 0;
            map.solids.push_back(b);
        } else if (kind == "kit") {
            ss >> map.kit;
            if (!safeName(map.kit) || !loadPieceKit(kitDirFor(path, map.kit) + L"kit.txt", map.pieceKit)) {
                logf("Map: kit '%s' missing on line %d", map.kit.c_str(), lineNo);
                return false;
            }
            map.kitDir = kitDirFor(path, map.kit);
        } else if (kind == "piece") {
            PiecePlacement p;
            ss >> p.piece >> p.pos.x >> p.pos.y >> p.pos.z >> p.yawDeg;
            const PieceKit::Def* def = ss ? map.pieceKit.find(p.piece) : nullptr;
            if (!def) {
                logf("Map: bad or unknown piece on line %d", lineNo);
                continue;
            }
            for (const auto& s : def->solids) map.solids.push_back(placeBox(s.first, s.second, p));
            map.pieces.push_back(p);
        } else if (kind == "spawn") {
            SpawnPoint s;
            ss >> s.pos.x >> s.pos.y >> s.pos.z >> s.yawDeg;
            if (!ss) {
                logf("Map: bad spawn on line %d", lineNo);
                continue;
            }
            map.spawns.push_back(s);
        } else if (kind == "pickup") {
            DirectX::XMFLOAT3 at{};
            ss >> at.x >> at.y >> at.z;
            if (!ss || map.pickups.size() >= 32) {
                logf("Map: bad pickup (or more than 32) on line %d", lineNo);
                continue;
            }
            map.pickups.push_back(at);
        } else {
            logf("Map: unknown entry '%s' on line %d", kind.c_str(), lineNo);
        }
    }
    logf("Map: '%s' loaded, %zu boxes, %zu pieces, %zu solids, %zu spawns, %zu pickups", map.name.c_str(),
         map.boxes.size(), map.pieces.size(), map.solids.size(), map.spawns.size(), map.pickups.size());
    out = std::move(map);
    return true;
}

} // namespace at
