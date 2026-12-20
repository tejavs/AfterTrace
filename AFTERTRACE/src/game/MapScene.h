#pragma once
// Draws a map's kit pieces. All placements are baked into one static model (one draw per material),
// built once per map and kept for the rest of the session.
#include "asset/Model.h"
#include "render/Renderer.h"
#include "sim/Map.h"

#include <future>
#include <map>
#include <memory>
#include <string>

namespace at {


class MapScene {
public:
    // Starts building `map`'s scene on a worker thread (does nothing if it is built or on its way).
    void prepare(Renderer& r, const MapData& map);
    // True once use() would return at once. Starts the work if nobody has.
    bool ready(Renderer& r, const MapData& map);
    void waitAll();  // before the renderer goes away
    // Model handle for `map`'s pieces, waiting for the build if it is not ready (-1: the map has no pieces).
    int use(Renderer& r, const MapData& map);
    static void draw(Renderer& r, int handle);

    // Bakes the placements into one model. Exposed for tests (no renderer needed).
    static bool bake(const MapData& map, ModelData& out, std::string& error);

private:
    static std::wstring keyOf(const MapData& map);
    std::map<std::wstring, std::future<std::shared_ptr<Renderer::PreparedModel>>> jobs_;
    std::map<std::wstring, int> built_;  // map identity -> model handle
};

} // namespace at
