#pragma once
#include "core/Config.h"
#include "net/Protocol.h"
#include "sim/Collision.h"
#include "sim/Echo.h"
#include "sim/Map.h"
#include "sim/Movement.h"

#include <array>
#include <cstdint>
#include <vector>

namespace at::net {

enum class BotSkill : uint8_t { Easy = 0, Normal = 1, Hard = 2, Count = 3 };
const char* botSkillName(BotSkill s);  // "Easy", "Normal", "Hard"

// How well a bot plays (tuning.cfg "bot.<easy|normal|hard>." keys).
struct BotParams {
    float reaction = 0.6f;      // seconds between seeing a clue and acting on it
    float aimErrorDeg = 6.0f;   // aim wobble around the guessed position
    float turnRateDeg = 240.0f; // fastest turn, degrees per second
    float lead = 0.3f;          // how far it guesses ahead of an echo (0 = aims at the echo, 1 = full echo delay)
    float fireConeDeg = 6.0f;   // fires once its aim is this close to where it wants to aim
    float memory = 4.0f;        // seconds a clue stays interesting
    bool useScan = false;       // uses Pulse Scan when it has no clue
    // Training target: walks slowly between two spots, never shoots, goes down after a hit or two.
    bool training = false;
    static constexpr float kTrainingPace = 0.3f;    // share of walking speed
    static constexpr float kTrainingHealth = 40.0f;

    static BotParams fromConfig(const Config& c, BotSkill skill);
};

// What the host shows a bot each tick: its own body and the world, never other players' live positions.
struct BotView {
    uint32_t tick = 0;
    const PlayerState* self = nullptr;
    const CollisionWorld* world = nullptr;
    const MapData* map = nullptr;
    const MoveParams* move = nullptr;
    const CombatParams* combat = nullptr;
    float echoDelay = 2.0f;  // seconds
};

// The decision making of one bot. It plays by the same rules as a person: it only knows what echoes,
// damage directions and its own Pulse Scans tell it, then produces the same input commands a client sends.
class BotBrain {
public:
    void reset(uint8_t id, uint32_t seed, const BotParams& params);
    void onSpawn(Vec3 pos, float yaw, uint32_t tick);
    void seeEcho(const Echo& e, uint32_t tick);           // a public echo (or one of its own scan's) of someone else
    void onDamaged(Vec3 roughSource, uint32_t tick);       // hit: roughly where it came from
    InputCmd think(const BotView& v);                       // one command per tick
    void setPatrol(Vec3 a, Vec3 b) { patrol_ = {a, b}; }      // training: the two spots
    uint32_t shotsFired() const { return shots_; }          // for the log and tests

private:
    struct Clue {
        bool valid = false;
        Vec3 pos;      // feet
        Vec3 dir;      // direction of travel (XZ, unit) or zero
        uint32_t seen = 0;  // tick the bot learned it
    };
    float rand01();
    float randRange(float a, float b) { return a + (b - a) * rand01(); }
    const Clue* pickTarget(const BotView& v) const;
    Vec3 guess(const Clue& c, const BotView& v) const;
    void pickRoamGoal(const BotView& v);
    bool groundAhead(const BotView& v, Vec3 dir, bool jumping = false) const;

    uint8_t id_ = 0;
    uint32_t rng_ = 1;
    BotParams p_;
    std::array<Clue, 17> clues_{};  // by player id (0..15); [16] = an anonymous threat (damage taken)
    uint32_t seq_ = 0;
    float yaw_ = 0, pitch_ = 0;
    // aim wobble, re-rolled every so often
    float wobbleYaw_ = 0, wobblePitch_ = 0;
    uint32_t wobbleUntil_ = 0;
    // movement
    Vec3 goal_;
    bool hasGoal_ = false;
    uint32_t goalUntil_ = 0;
    int strafe_ = 1;
    uint32_t strafeUntil_ = 0;
    Vec3 lastCheckPos_;
    uint32_t lastCheckTick_ = 0;
    int stuck_ = 0;
    uint32_t detourUntil_ = 0;
    uint32_t edgeUntil_ = 0;  // backing away from a drop: no jumping
    float detourYaw_ = 0;
    uint32_t shots_ = 0;
    std::array<Vec3, 2> patrol_{};
    size_t patrolLeg_ = 1;
    InputCmd patrolStep(const BotView& v, InputCmd cmd);
};

} // namespace at::net
