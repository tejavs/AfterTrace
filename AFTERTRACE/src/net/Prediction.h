#pragma once
#include "net/Protocol.h"
#include "sim/Collision.h"
#include "sim/Movement.h"

#include <array>

namespace at::net {

// Client-side prediction for the local player. Every input command is simulated immediately
// (so movement feels instant) and remembered. When the host's snapshot says where the player
// really was after command N, the prediction for N is compared; if it differs, the state is
// reset to the host's and all later commands are replayed.
class Predictor {
public:
    void reset(const PlayerState& state, uint32_t firstSeq);
    void setWorld(const CollisionWorld* world, const MoveParams& params, const CombatParams& combat) {
        world_ = world;
        params_ = params;
        combat_ = combat;
    }

    // Snare zones from the latest snapshot: the predicted player is slowed inside them like on the host.
    void setSnares(const std::vector<SnareZone>& zones) { snares_ = zones; }

    PlayerTick predict(const InputCmd& cmd, float dt);  // stair snap for the camera, and whether a shot fired
    bool reconcile(uint32_t ackSeq, const PlayerState& server, float dt);  // true if corrected

    const PlayerState& state() const { return state_; }
    uint32_t corrections() const { return corrections_; }

private:
    struct Entry {
        InputCmd cmd;
        PlayerState after;
        bool valid = false;
    };
    static constexpr uint32_t kHistory = 256;

    const CollisionWorld* world_ = nullptr;
    MoveParams params_;
    CombatParams combat_;
    PlayerState state_;
    std::vector<SnareZone> snares_;
    void markSlowed() { state_.slowed = state_.alive && insideAnySnare(snares_, state_.pos, combat_.grenadeRadius); }
    std::array<Entry, kHistory> history_{};
    uint32_t firstSeq_ = 0;
    uint32_t latestSeq_ = 0;
    uint32_t corrections_ = 0;
};

} // namespace at::net
