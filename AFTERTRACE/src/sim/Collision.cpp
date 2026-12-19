#include "sim/Collision.h"

#include <algorithm>

namespace at {

namespace {

constexpr float kEps = 1e-4f;  // touching surfaces do not count as overlapping

bool overlapX(const AABB& a, const AABB& b) { return a.max.x > b.min.x + kEps && a.min.x < b.max.x - kEps; }
bool overlapY(const AABB& a, const AABB& b) { return a.max.y > b.min.y + kEps && a.min.y < b.max.y - kEps; }
bool overlapZ(const AABB& a, const AABB& b) { return a.max.z > b.min.z + kEps && a.min.z < b.max.z - kEps; }

// Clip a displacement along one axis so `self` stops at the face of `other`.
float clip(float d, float selfMin, float selfMax, float otherMin, float otherMax) {
    if (d > 0 && selfMax <= otherMin + kEps) return std::clamp(otherMin - selfMax, 0.0f, d);
    if (d < 0 && selfMin >= otherMax - kEps) return std::clamp(otherMax - selfMin, d, 0.0f);
    return d;
}

bool changed(float a, float b) { return std::fabs(a - b) > 1e-7f; }

} // namespace

void CollisionWorld::build(const std::vector<BoxInstance>& boxes) {
    solids_.clear();
    for (const BoxInstance& b : boxes) {
        Vec3 c{b.center.x, b.center.y, b.center.z};
        Vec3 h{b.size.x * 0.5f, b.size.y * 0.5f, b.size.z * 0.5f};
        solids_.push_back({c - h, c + h});
    }
}

MoveResult CollisionWorld::move(const AABB& box, Vec3 delta) const {
    MoveResult r;
    AABB b = box;

    float dy = delta.y;
    for (const AABB& o : solids_)
        if (overlapX(b, o) && overlapZ(b, o)) dy = clip(dy, b.min.y, b.max.y, o.min.y, o.max.y);
    r.hitY = changed(dy, delta.y);
    b = b.offset({0, dy, 0});

    float dx = delta.x;
    for (const AABB& o : solids_)
        if (overlapY(b, o) && overlapZ(b, o)) dx = clip(dx, b.min.x, b.max.x, o.min.x, o.max.x);
    r.hitX = changed(dx, delta.x);
    b = b.offset({dx, 0, 0});

    float dz = delta.z;
    for (const AABB& o : solids_)
        if (overlapX(b, o) && overlapY(b, o)) dz = clip(dz, b.min.z, b.max.z, o.min.z, o.max.z);
    r.hitZ = changed(dz, delta.z);

    r.delta = {dx, dy, dz};
    return r;
}

bool CollisionWorld::segmentBlocked(Vec3 a, Vec3 b) const {
    const Vec3 d = b - a;
    const float da[3] = {d.x, d.y, d.z};
    const float pa[3] = {a.x, a.y, a.z};
    for (const AABB& o : solids_) {
        const float mn[3] = {o.min.x, o.min.y, o.min.z};
        const float mx[3] = {o.max.x, o.max.y, o.max.z};
        float t0 = 0.0f, t1 = 1.0f;
        bool miss = false;
        for (int axis = 0; axis < 3 && !miss; ++axis) {
            if (std::fabs(da[axis]) < 1e-8f) {
                if (pa[axis] <= mn[axis] || pa[axis] >= mx[axis]) miss = true;
                continue;
            }
            float inv = 1.0f / da[axis];
            float tn = (mn[axis] - pa[axis]) * inv;
            float tf = (mx[axis] - pa[axis]) * inv;
            if (tn > tf) std::swap(tn, tf);
            t0 = std::max(t0, tn);
            t1 = std::min(t1, tf);
            if (t0 > t1) miss = true;
        }
        // Ignore grazing hits at the very ends (points resting on a surface).
        if (!miss && t1 - t0 > 1e-4f && t0 < 0.999f && t1 > 0.001f) return true;
    }
    return false;
}

bool CollisionWorld::overlapsAny(const AABB& box) const {
    for (const AABB& o : solids_)
        if (overlapX(box, o) && overlapY(box, o) && overlapZ(box, o)) return true;
    return false;
}

} // namespace at
