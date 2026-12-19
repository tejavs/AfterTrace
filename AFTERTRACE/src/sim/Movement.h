#pragma once
#include "core/Config.h"
#include "core/Math.h"
#include "sim/Collision.h"
#include "sim/Combat.h"

namespace at {

// Tunable movement values (assets/config/tuning.cfg, "player." and "move." keys).
struct MoveParams {
    float radius = 0.35f;       // half width of the player box
    float height = 1.8f;
    float eyeHeight = 1.6f;
    float walkSpeed = 7.0f;     // m/s
    float groundAccel = 12.0f;
    float airAccel = 2.5f;
    float friction = 8.0f;
    float stopSpeed = 2.0f;
    float gravity = 20.0f;      // m/s^2
    float jumpVelocity = 7.5f;  // m/s, peak height = v^2 / 2g
    float stepHeight = 0.55f;   // tallest ledge walked up without jumping
    float maxFallSpeed = 40.0f;
    float slowedSpeed = 0.45f;  // speed multiplier inside a Snare Grenade zone

    static MoveParams fromConfig(const Config& c);
};

// One tick of player intent. This is exactly what a client will send to the host in M2.
struct MoveInput {
    float forward = 0;  // -1..1 (S..W)
    float right = 0;    // -1..1 (A..D)
    float yaw = 0;      // radians
    float pitch = 0;    // radians, + = up (aim)
    bool jump = false;
    bool fire = false;
    uint8_t slot = 0;   // wanted weapon slot (0 or 1)
    bool scan = false;  // use Pulse Scan
    bool clone = false; // use Phantom Clone
    bool grenade = false; // throw a Snare Grenade (if carrying one)
};

struct PlayerState {
    Vec3 pos;  // feet position (bottom centre of the player box)
    Vec3 vel;
    bool grounded = false;
    bool alive = true;     // set by the host; dead players stand still until they respawn
    WeaponState weapons;   // predicted with movement
    AbilityState abilities;
    uint8_t grenades = 0;  // Snare Grenades carried
    bool slowed = false;   // inside a Snare zone: set before each tick by whoever simulates (host / predictor)
};

AABB playerBox(Vec3 feet, const MoveParams& p);

// Advances the player one fixed tick. Pure function of its inputs, so host and client produce
// identical results. Returns the vertical snap from stepping up/down stairs (for camera smoothing).
float simulateMove(PlayerState& s, const MoveInput& in, const CollisionWorld& world,
                   const MoveParams& p, float dt);

// One full player tick: movement then weapons (dead players get no movement or fire).
struct PlayerTick {
    float snap = 0;      // stair snap, for camera smoothing
    bool fired = false;  // a shot left the barrel (weapons.shots is its number)
    AbilityUse used;     // abilities that went off this tick
    bool threw = false;  // a Snare Grenade left the hand
};
PlayerTick simulatePlayer(PlayerState& s, const MoveInput& in, const CollisionWorld& world, const MoveParams& p,
                          const CombatParams& c, float dt);

} // namespace at
