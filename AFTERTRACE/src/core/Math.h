#pragma once
#include <cmath>

namespace at {

// Plain 3D vector for simulation code (easy to serialise over the network later).
// Coordinates: metres, Y up, yaw 0 faces +Z.
struct Vec3 {
    float x = 0, y = 0, z = 0;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(Vec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(Vec3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(Vec3 o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }
inline float lengthXZ(Vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline Vec3 normalize(Vec3 v) {
    float l = length(v);
    return l > 1e-8f ? v * (1.0f / l) : Vec3{0, 0, 1};
}

// Unit forward/right vectors on the ground plane for a yaw angle.
inline Vec3 forwardXZ(float yaw) { return {std::sin(yaw), 0, std::cos(yaw)}; }
inline Vec3 rightXZ(float yaw) { return {std::cos(yaw), 0, -std::sin(yaw)}; }

} // namespace at
