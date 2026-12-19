#pragma once
// Draws a map's kit pieces. All placements are baked into one static model (one draw per material),
// built once per map and kept for the rest of the session.
#include "asset/Model.h"
#include "sim/Map.h"

#include <map>
#include <string>

namespace at {

class Renderer;

class MapScene {
public:
    // Model handle for `map`'s pieces, built on first use (-1: the map has no pieces).
    int use(Renderer& r, const MapData& map);
    static void draw(Renderer& r, int handle);

    // Bakes the placements into one model. Exposed for tests (no renderer needed).
    static bool bake(const MapData& map, ModelData& out, std::string& error);

private:
    std::map<std::wstring, int> built_;  // map identity -> model handle
};

} // namespace at
