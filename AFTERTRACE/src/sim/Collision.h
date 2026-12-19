#pragma once
#include "core/Math.h"
#include "render/RenderTypes.h"

#include <vector>

namespace at {

struct AABB {
    Vec3 min, max;
    AABB offset(Vec3 d) const { return {min + d, max + d}; }
};

struct MoveResult {
    Vec3 delta;  // displacement actually applied
    bool hitX = false, hitY = false, hitZ = false;
};

// Static level geometry as axis-aligned boxes. Movement is swept one axis at a time
// (Y, then X, then Z) and clipped against every solid, so fast movement cannot tunnel.
class CollisionWorld {
public:
    void clear() { solids_.clear(); }
    void addBox(const AABB& box) { solids_.push_back(box); }
    void build(const std::vector<BoxInstance>& boxes);

    MoveResult move(const AABB& box, Vec3 delta) const;
    bool overlapsAny(const AABB& box) const;
    // True if the straight segment a->b passes through any solid (line-of-sight test).
    bool segmentBlocked(Vec3 a, Vec3 b) const;
    const std::vector<AABB>& solids() const { return solids_; }

private:
    std::vector<AABB> solids_;
};

} // namespace at
