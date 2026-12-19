#include "sim/Grenade.h"

#include <algorithm>
#include <cmath>

namespace at {

namespace {
constexpr float kBodyCentre = 0.9f;  // feet -> middle of the player box
}

void grenadeThrow(Vec3 feet, float yaw, float pitch, const MoveParams& p, const CombatParams& c,
                  const CollisionWorld& world, Vec3& pos, Vec3& vel) {
    const Vec3 eye{feet.x, feet.y + p.eyeHeight - 0.15f, feet.z};
    // Aim a little above the crosshair so a level throw arcs instead of dropping at once.
    const Vec3 dir = aimDirection(yaw, std::min(pitch + 0.12f, 1.45f));
    const Vec3 ahead = eye + dir * 0.6f;
    const float f = raycastFraction(world, eye, ahead);
    pos = eye + dir * (0.6f * std::max(0.0f, f - 0.1f));
    vel = dir * c.grenadeThrowSpeed;
}

bool stepGrenade(GrenadeShot& g, const CollisionWorld& world, const MoveParams& p, const CombatParams& c, float dt) {
    g.age += dt;
    g.vel.y = std::max(g.vel.y - p.gravity * dt, -p.maxFallSpeed);
    const Vec3 next = g.pos + g.vel * dt;
    const float f = raycastFraction(world, g.pos, next);
    if (f < 1.0f) {
        // Stop just short of the surface so the zone's centre is not inside a wall or the floor.
        const Vec3 d = next - g.pos;
        const float len = std::sqrt(dot(d, d));
        const float back = len > 1e-4f ? std::min(f, 0.08f / len) : 0.0f;
        g.pos = g.pos + d * std::max(0.0f, f - back);
        return true;
    }
    g.pos = next;
    return g.age >= c.grenadeFuse;
}

bool insideSnare(const SnareZone& z, Vec3 feet, float radius) {
    const Vec3 d = Vec3{feet.x, feet.y + kBodyCentre, feet.z} - z.center;
    return dot(d, d) <= radius * radius;
}

bool insideAnySnare(const std::vector<SnareZone>& zones, Vec3 feet, float radius) {
    for (const SnareZone& z : zones)
        if (insideSnare(z, feet, radius)) return true;
    return false;
}

} // namespace at
