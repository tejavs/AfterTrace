#pragma once
#include "net/Prediction.h"
#include "net/Protocol.h"
#include "platform/Input.h"
#include "render/RenderTypes.h"

namespace at {

// The player at this keyboard: mouse look, building input commands, client-side prediction,
// and the first-person camera.
class LocalPlayer {
public:
    void reset(const net::MatchStart& start, const CollisionWorld* world);

    void look(const Input& input, float sensX, float sensY);  // sensY < 0: inverted
    struct MoveKeys {  // key bindings for the held keys (the rest are handled by App)
        int forward = 'W', back = 'S', left = 'A', right = 'D', fire = VK_LBUTTON;
    };
    void setKeys(const MoveKeys& k) { keys_ = k; }
    void queueJump();
    void selectSlot(int slot) { slot_ = static_cast<uint8_t>(slot & 1); }
    void toggleSlot() { slot_ ^= 1; }
    void blockFireUntilRelease() { fireBlocked_ = true; }
    void queueAbility(uint8_t button) { abilityQueued_ |= button; }  // net::kButtonScan / kButtonClone / kButtonGrenade
    void setSnares(const std::vector<SnareZone>& zones) { predictor_.setSnares(zones); }
    bool takeFired() {  // a predicted shot left the barrel since the last call
        bool f = firedThisStep_;
        firedThisStep_ = false;
        return f;
    }
    bool respawned() {  // the host brought us back since the last call
        bool r = respawned_;
        respawned_ = false;
        return r;
    }
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    void setPitch(float radians) { pitch_ = radians; }
    void faceSpawn(float yaw) {  // a new round put us back at a spawn point
        yaw_ = yaw;
        pitch_ = 0;
    }

    // Builds this tick's command (empty if `active` is false), predicts it locally and returns it
    // so it can be sent to the host.
    net::InputCmd step(const Input& input, bool active, float dt);
    void reconcile(const net::Snapshot& snapshot, float dt);

    Camera camera(float alpha, float fovDeg) const;
    const PlayerState& state() const { return predictor_.state(); }
    uint32_t corrections() const { return predictor_.corrections(); }

private:
    MoveKeys keys_;
    net::Predictor predictor_;
    MoveParams params_;
    uint32_t nextSeq_ = 1;  // keeps counting across matches
    float yaw_ = 0, pitch_ = 0;
    bool jumpQueued_ = false;
    float jumpBufferLeft_ = 0;
    Vec3 prevPos_;
    float viewOffset_ = 0, prevViewOffset_ = 0;
    uint8_t slot_ = 0;
    bool firedThisStep_ = false;
    bool respawned_ = false;
    bool fireBlocked_ = false;
    uint8_t abilityQueued_ = 0;
};

} // namespace at
