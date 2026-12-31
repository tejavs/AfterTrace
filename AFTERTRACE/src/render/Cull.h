#pragma once
// View culling for the big map scenes: which boxes can be on screen for a camera.
#include "asset/Model.h"

#include <DirectXMath.h>

#include <algorithm>

#include <array>

namespace at {

class Frustum {
public:
    // viewProj: row-vector matrix (clip = position * viewProj) with Direct3D depth (0..w).
    explicit Frustum(const DirectX::XMFLOAT4X4& m) {
        auto plane = [&](int col, float sign, bool withW) {
            const float w = withW ? 1.0f : 0.0f;
            return DirectX::XMFLOAT4{w * m.m[0][3] + sign * m.m[0][col], w * m.m[1][3] + sign * m.m[1][col],
                                     w * m.m[2][3] + sign * m.m[2][col], w * m.m[3][3] + sign * m.m[3][col]};
        };
        planes_ = {plane(0, 1, true), plane(0, -1, true), plane(1, 1, true), plane(1, -1, true), plane(2, 1, false), plane(2, -1, true)};
    }
    // False only if the box is certainly off screen.
    bool sees(const DirectX::XMFLOAT3& mn, const DirectX::XMFLOAT3& mx) const {
        for (const DirectX::XMFLOAT4& p : planes_) {
            const float d = p.x * (p.x > 0 ? mx.x : mn.x) + p.y * (p.y > 0 ? mx.y : mn.y) + p.z * (p.z > 0 ? mx.z : mn.z) + p.w;
            if (d < 0) return false;
        }
        return true;
    }

private:
    std::array<DirectX::XMFLOAT4, 6> planes_;
};

// Decides which parts of a map scene to draw: in view, and in full or simplified form by distance.
class SceneView {
public:
    static constexpr float kFullDetail = 18.0f;  // metres
    SceneView(const DirectX::XMFLOAT4X4& viewProj, DirectX::XMFLOAT3 eye) : frustum_(viewProj), eye_(eye) {}
    bool draws(const Primitive& p) const {
        if (!p.bounded) return true;
        auto gap = [](float v, float a, float b) { return std::max({a - v, 0.0f, v - b}); };
        const float x = gap(eye_.x, p.boundsMin.x, p.boundsMax.x), y = gap(eye_.y, p.boundsMin.y, p.boundsMax.y),
                    z = gap(eye_.z, p.boundsMin.z, p.boundsMax.z);
        return (x * x + y * y + z * z > kFullDetail * kFullDetail) == p.coarse && frustum_.sees(p.boundsMin, p.boundsMax);
    }

private:
    Frustum frustum_;
    DirectX::XMFLOAT3 eye_;
};

} // namespace at
