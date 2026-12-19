#pragma once
#include "core/Math.h"
#include "sim/Collision.h"
#include "sim/Combat.h"
#include "sim/Movement.h"

#include <cstdint>
#include <vector>

namespace at {

// A Snare Grenade in flight (host authoritative; clients get positions in snapshots).
struct GrenadeShot {
    uint16_t id = 0;
    uint8_t owner = 0;
    Vec3 pos;
    Vec3 vel;
    float age = 0;
};

// The zone a burst leaves: a sphere of CombatParams::grenadeRadius around `center`. Everyone whose body
// centre is inside is slowed and shown live to everyone until endTick.
struct SnareZone {
    uint16_t id = 0;
    uint8_t owner = 0;
    Vec3 center;
    uint32_t startTick = 0;
    uint32_t endTick = 0;
};

// Where a throw starts (just in front of the eye, pulled back if that is inside a wall) and its velocity.
void grenadeThrow(Vec3 feet, float yaw, float pitch, const MoveParams& p, const CombatParams& c,
                  const CollisionWorld& world, Vec3& pos, Vec3& vel);
// One tick of flight under gravity. Returns true when it bursts (hit something, or the fuse ran out);
// `pos` is then the burst point, just off the surface it hit.
bool stepGrenade(GrenadeShot& g, const CollisionWorld& world, const MoveParams& p, const CombatParams& c, float dt);
// Is a player standing at `feet` inside the zone?
bool insideSnare(const SnareZone& z, Vec3 feet, float radius);
bool insideAnySnare(const std::vector<SnareZone>& zones, Vec3 feet, float radius);

} // namespace at
