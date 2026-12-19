#include "game/LocalPlayer.h"

#include <algorithm>
#include <cmath>

namespace at {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kJumpBufferSeconds = 0.15f;
}

void LocalPlayer::reset(const net::MatchStart& start, const CollisionWorld* world) {
    params_ = start.params;
    predictor_.setWorld(world, params_, start.combat);
    PlayerState s;
    s.pos = start.spawnPos;
    s.weapons.loadout = start.loadout;
    s.weapons.refill(start.combat);
    slot_ = 0;
    firedThisStep_ = respawned_ = false;
    predictor_.reset(s, nextSeq_);
    prevPos_ = s.pos;
    yaw_ = start.spawnYaw;
    pitch_ = 0;
    jumpQueued_ = false;
    viewOffset_ = prevViewOffset_ = 0;
}

void LocalPlayer::look(const Input& input, float sensX, float sensY) {
    yaw_ = std::remainder(yaw_ + input.mouseDX() * sensX, 2.0f * kPi);
    pitch_ = std::clamp(pitch_ - input.mouseDY() * sensY, -89.0f * kPi / 180.0f, 89.0f * kPi / 180.0f);
}

void LocalPlayer::queueJump() {
    jumpQueued_ = true;
    jumpBufferLeft_ = kJumpBufferSeconds;
}

net::InputCmd LocalPlayer::step(const Input& input, bool active, float dt) {
    prevPos_ = predictor_.state().pos;
    prevViewOffset_ = viewOffset_;

    net::InputCmd cmd;
    cmd.seq = nextSeq_++;
    cmd.yaw = yaw_;
    cmd.pitch = pitch_;
    if (active) {
        cmd.forward = static_cast<int8_t>((input.down(keys_.forward) ? 1 : 0) - (input.down(keys_.back) ? 1 : 0));
        cmd.right = static_cast<int8_t>((input.down(keys_.right) ? 1 : 0) - (input.down(keys_.left) ? 1 : 0));
        if (jumpQueued_) cmd.buttons |= net::kButtonJump;
        if (fireBlocked_ && !input.down(keys_.fire)) fireBlocked_ = false;
        if (input.down(keys_.fire) && !fireBlocked_) cmd.buttons |= net::kButtonFire;
    }
    if (active) cmd.buttons |= abilityQueued_;  // one command only; the host checks the cooldown
    abilityQueued_ = 0;
    if (slot_ == 1) cmd.buttons |= net::kButtonSlot2;  // kept while inactive (menus) so the weapon stays

    const bool couldJump = predictor_.state().grounded;
    const PlayerTick t = predictor_.predict(cmd, dt);
    const float snap = t.snap;
    if (t.fired) firedThisStep_ = true;
    if (jumpQueued_) {
        jumpBufferLeft_ -= dt;
        if (couldJump || jumpBufferLeft_ <= 0 || !active) jumpQueued_ = false;
    }
    viewOffset_ = std::clamp(viewOffset_ - snap, -1.0f, 1.0f) * std::exp(-dt * 14.0f);
    return cmd;
}

void LocalPlayer::reconcile(const net::Snapshot& snapshot, float dt) {
    Vec3 before = predictor_.state().pos;
    const bool wasAlive = predictor_.state().alive;
    if (predictor_.reconcile(snapshot.ackSeq, snapshot.self, dt)) {
        if (!wasAlive && predictor_.state().alive) {
            respawned_ = true;
            yaw_ = snapshot.spawnYaw;
            pitch_ = 0;
            slot_ = predictor_.state().weapons.slot;
        }
        // A big correction (respawn/teleport) should not be interpolated across the map.
        Vec3 d = predictor_.state().pos - before;
        if (dot(d, d) > 4.0f) prevPos_ = predictor_.state().pos;
    }
}

Camera LocalPlayer::camera(float alpha, float fovDeg) const {
    Camera c;
    Vec3 feet = lerp(prevPos_, predictor_.state().pos, alpha);
    float offset = prevViewOffset_ + (viewOffset_ - prevViewOffset_) * alpha;
    c.pos = {feet.x, feet.y + params_.eyeHeight + offset, feet.z};
    c.yaw = yaw_;
    c.pitch = pitch_;
    c.fovDeg = fovDeg;
    return c;
}

} // namespace at
