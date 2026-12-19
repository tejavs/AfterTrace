#include "sim/Movement.h"

#include <algorithm>

namespace at {

MoveParams MoveParams::fromConfig(const Config& c) {
    MoveParams p;
    p.radius = c.getFloat("player.radius", p.radius);
    p.height = c.getFloat("player.height", p.height);
    p.eyeHeight = c.getFloat("player.eye_height", p.eyeHeight);
    p.walkSpeed = c.getFloat("move.walk_speed", p.walkSpeed);
    p.groundAccel = c.getFloat("move.ground_accel", p.groundAccel);
    p.airAccel = c.getFloat("move.air_accel", p.airAccel);
    p.friction = c.getFloat("move.friction", p.friction);
    p.stopSpeed = c.getFloat("move.stop_speed", p.stopSpeed);
    p.gravity = c.getFloat("move.gravity", p.gravity);
    p.jumpVelocity = c.getFloat("move.jump_velocity", p.jumpVelocity);
    p.stepHeight = c.getFloat("move.step_height", p.stepHeight);
    p.maxFallSpeed = c.getFloat("move.max_fall_speed", p.maxFallSpeed);
    p.slowedSpeed = std::clamp(c.getFloat("grenade.slow", p.slowedSpeed), 0.05f, 1.0f);
    return p;
}

AABB playerBox(Vec3 feet, const MoveParams& p) {
    return {{feet.x - p.radius, feet.y, feet.z - p.radius},
            {feet.x + p.radius, feet.y + p.height, feet.z + p.radius}};
}

namespace {

void applyFriction(Vec3& vel, const MoveParams& p, float dt) {
    float speed = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    if (speed < 1e-4f) {
        vel.x = vel.z = 0;
        return;
    }
    float drop = std::max(speed, p.stopSpeed) * p.friction * dt;
    float scale = std::max(speed - drop, 0.0f) / speed;
    vel.x *= scale;
    vel.z *= scale;
}

// Quake-style acceleration: only adds speed along the wished direction, up to wishSpeed.
void accelerate(Vec3& vel, Vec3 wishDir, float wishSpeed, float accel, float dt) {
    float current = vel.x * wishDir.x + vel.z * wishDir.z;
    float add = wishSpeed - current;
    if (add <= 0) return;
    float amount = std::min(accel * dt * wishSpeed, add);
    vel.x += amount * wishDir.x;
    vel.z += amount * wishDir.z;
}

float horizontalSq(Vec3 v) { return v.x * v.x + v.z * v.z; }

} // namespace

float simulateMove(PlayerState& s, const MoveInput& in, const CollisionWorld& world,
                   const MoveParams& p, float dt) {
    Vec3 wish = forwardXZ(in.yaw) * std::clamp(in.forward, -1.0f, 1.0f) +
                rightXZ(in.yaw) * std::clamp(in.right, -1.0f, 1.0f);
    float wishLen = lengthXZ(wish);
    if (wishLen > 1e-4f) wish = wish * (1.0f / wishLen);
    float wishSpeed = p.walkSpeed * std::min(wishLen, 1.0f) * (s.slowed ? p.slowedSpeed : 1.0f);

    const bool wasGrounded = s.grounded;
    bool jumped = false;
    if (s.grounded) {
        if (in.jump) {
            s.vel.y = p.jumpVelocity;
            s.grounded = false;
            jumped = true;
        } else {
            applyFriction(s.vel, p, dt);
        }
        accelerate(s.vel, wish, wishSpeed, p.groundAccel, dt);
    } else {
        accelerate(s.vel, wish, wishSpeed, p.airAccel, dt);
    }
    s.vel.y = std::max(s.vel.y - p.gravity * dt, -p.maxFallSpeed);

    const Vec3 d = s.vel * dt;
    const AABB box = playerBox(s.pos, p);
    MoveResult r = world.move(box, d);
    float snap = 0;

    // Stairs: if a grounded walk was blocked, retry the move raised by stepHeight and keep it
    // if it gets further and ends standing on something.
    if (wasGrounded && !jumped && (r.hitX || r.hitZ) && p.stepHeight > 0) {
        AABB b = box;
        MoveResult up = world.move(b, {0, p.stepHeight, 0});
        b = b.offset(up.delta);
        MoveResult side = world.move(b, {d.x, 0, d.z});
        b = b.offset(side.delta);
        MoveResult down = world.move(b, {0, -up.delta.y + std::min(d.y, 0.0f), 0});
        b = b.offset(down.delta);
        if (down.hitY && horizontalSq(side.delta) > horizontalSq(r.delta) + 1e-8f) {
            r.delta = b.min - box.min;
            r.hitX = side.hitX;
            r.hitZ = side.hitZ;
            r.hitY = true;
            snap = r.delta.y - d.y;
        }
    }

    s.pos += r.delta;
    if (r.hitX) s.vel.x = 0;
    if (r.hitZ) s.vel.z = 0;
    if (r.hitY) s.vel.y = 0;
    s.grounded = r.hitY && d.y <= 0;

    // Keep feet on the ground when walking down stairs instead of briefly falling.
    if (wasGrounded && !jumped && !s.grounded) {
        MoveResult down = world.move(playerBox(s.pos, p), {0, -p.stepHeight, 0});
        if (down.hitY) {
            s.pos += down.delta;
            s.grounded = true;
            s.vel.y = 0;
            snap += down.delta.y;
        }
    }
    return snap;
}

PlayerTick simulatePlayer(PlayerState& s, const MoveInput& in, const CollisionWorld& world, const MoveParams& p,
                          const CombatParams& c, float dt) {
    PlayerTick t;
    MoveInput m = in;
    if (!s.alive) {
        m.forward = m.right = 0;
        m.jump = m.fire = m.scan = m.clone = m.grenade = false;
    }
    t.snap = simulateMove(s, m, world, p, dt);
    t.fired = stepWeapons(s.weapons, FireInput{m.fire, m.slot}, s.alive, c, dt);
    t.used = stepAbilities(s.abilities, m.scan, m.clone, s.alive, c, dt);
    if (m.grenade && s.alive && s.grenades > 0) {
        --s.grenades;
        t.threw = true;
    }
    return t;
}

} // namespace at
