#pragma once
#include "core/Config.h"
#include "core/Math.h"
#include "sim/Movement.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace at {

constexpr int kTickRate = 60;  // fixed simulation rate shared by host and clients

// Kinds of clue an echo can show. Ability and Clone arrive with M7.
enum class EchoType : uint8_t { Move = 1, Jump = 2, Idle = 3, Shot = 4, Damage = 5, Ability = 6, Clone = 7 };

constexpr size_t kMaxEchoPath = 16;

// A historical clue: where a player was and what they did. Never a live marker.
struct Echo {
    uint32_t id = 0;
    uint8_t owner = 0;
    EchoType type = EchoType::Move;
    uint32_t tick = 0;     // server tick when the action happened
    uint32_t dueTick = 0;  // server tick when it may be shown (tick + delay)
    Vec3 pos;              // where the afterimage stands (feet)
    float yaw = 0;
    std::vector<Vec3> path;  // Move/Jump: route leading to pos, oldest first (feet positions)
                             // Shot: muzzle, then where each pellet stopped
    uint8_t detail = 0;      // Shot: weapon id. Damage: 1 = the hit was fatal
    float pitch = 0;         // Shot: aim pitch
};

// Echo tuning (assets/config/tuning.cfg "echo." keys; the host's values are used by everyone).
struct EchoSettings {
    float delay = 2.0f;          // minimum age before a normal echo is shown (s)
    float lifetime = 1.5f;       // how long it stays visible (s)
    float trailDuration = 3.0f;  // longest route a single movement echo carries (s)
    int maxActive = 3;           // visible echoes per player
    float historyWindow = 5.0f;  // movement history kept by the host (s)
    float ownOpacity = 0.0f;     // 0 = your own echoes are hidden; above 0 shows them this faintly
    float moveDistance = 3.5f;   // metres moved between movement echoes
    float minInterval = 0.5f;    // shortest time between echoes of one player (s)
    float idleInterval = 5.0f;   // standing still still leaks a faint pulse this often (s, 0 = never)

    static EchoSettings fromConfig(const Config& c);
    uint32_t delayTicks() const { return static_cast<uint32_t>(delay * kTickRate + 0.5f); }
    uint32_t lifetimeTicks() const { return static_cast<uint32_t>(lifetime * kTickRate + 0.5f); }
};

// Host-side recorder for one player. Fed every simulated tick, it keeps a short movement
// history and decides when an action becomes an echo.
class EchoRecorder {
public:
    struct Sample {
        uint32_t tick;
        Vec3 pos;
        bool grounded;
    };

    void reset(uint8_t owner, uint32_t tick, Vec3 pos);
    void record(uint32_t tick, const PlayerState& before, const PlayerState& after, float yaw, bool jumped,
                const EchoSettings& s, std::vector<Echo>& out);
    const std::deque<Sample>& history() const { return history_; }

private:
    std::vector<Vec3> pathSince(uint32_t fromTick) const;

    uint8_t owner_ = 0;
    std::deque<Sample> history_;
    Vec3 lastEchoPos_;
    uint32_t lastEchoTick_ = 0;
    uint32_t lastMoveEchoTick_ = 0;
    bool inJump_ = false;
    uint32_t jumpTick_ = 0;
    Vec3 apex_;
    float jumpYaw_ = 0;
};

} // namespace at
