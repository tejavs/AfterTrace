#pragma once
// Match combat feedback on this PC: health/ammo HUD, hit markers, a deliberately rough damage
// direction indicator, kill feed, death screen, and the first-person gun's motion.
// Everything here only shows what the host already decided (or, for the local player's own gun,
// what prediction says); it never decides hits or damage.
#include "game/WeaponModels.h"
#include "net/Protocol.h"
#include "render/RenderTypes.h"
#include "sim/Movement.h"

#include <functional>
#include <string>
#include <vector>

struct ImDrawList;

namespace at {

struct HudOptions {
    bool reduceFlashes = false;  // no muzzle flash glow, no red damage flash
    float uiScale = 1.0f;
};

class CombatHud {
public:
    void reset(const CombatParams& combat, uint8_t localId);

    // Host-confirmed state of the local player (from snapshots).
    void setStatus(uint8_t health, bool spawnProtected, uint16_t respawnTicks, bool alive);
    void onDamage(const net::DamageInfo& d);
    void onHitConfirm(const net::HitConfirm& h);
    void onKill(const net::KillInfo& k);
    void setScores(const std::vector<net::ScoreLine>& s) { scores_ = s; }
    void setPersonalColor(DirectX::XMFLOAT3 c) { personal_ = c; }  // your tracers and your name
    void setRounds(uint8_t rounds, uint8_t round) {  // multi-round matches: the scoreboard shows round wins
        rounds_ = rounds;
        round_ = round;
    }
    // The local gun fired (prediction): kick, flash, and tracers from `muzzle` along `dirs`.
    void onLocalShot(int weapon, Vec3 muzzle, Vec3 eye, const std::vector<Vec3>& dirs, const CollisionWorld& world);

    void update(float dt, float speed, bool grounded);
    ViewGunPose gunPose(const WeaponState& w) const;
    // Tracer and impact glow for this frame.
    void buildFx(std::vector<FxVertex>& out, Vec3 eye) const;

    using NameFn = std::function<std::string(uint8_t)>;
    void draw(ImDrawList* dl, float x, float y, float w, float h, const PlayerState& self, float viewYaw,
              const NameFn& name, bool showScores, const HudOptions& o) const;

    void setReduceFlashes(bool r) { reduceFlashes_ = r; }  // also tones down the gun's flash
    void setReplay(int echoCount) { replayEchoes_ = echoCount; }  // killer replay: how many clues are shown
    bool alive() const { return alive_; }
    int health() const { return health_; }
    int lastKiller() const { return lastKiller_; }

private:
    struct Indicator {
        float yaw;  // world yaw towards the (approximate) attacker
        float age;
        float strength;
    };
    struct Tracer {
        Vec3 a, b;
        float age;
        float width;
    };
    struct DamagePopup {  // a damage number rising next to the crosshair
        int amount;
        uint8_t flags;
        float age;
        float side;  // -1 / +1: alternate sides so quick hits do not overlap
    };
    struct FeedLine {
        net::KillInfo kill;
        float age;
    };

    CombatParams combat_;
    uint8_t localId_ = 0;
    int health_ = 100;
    bool spawnProtected_ = false;
    bool alive_ = true;
    float respawnIn_ = 0;
    int lastKiller_ = -1;
    float hitMarker_ = 0;  // seconds left
    uint8_t hitFlags_ = 0;
    float hitAge_ = 10;      // seconds since the last confirmed hit (drives the marker pop and sparks)
    float killBanner_ = 0;   // seconds left of the "ELIMINATED" callout
    std::vector<DamagePopup> popups_;
    float damageFlash_ = 0;
    float kick_ = 0, flash_ = 0;
    float bobPhase_ = 0, bobAmount_ = 0;
    std::vector<Indicator> indicators_;
    std::vector<Tracer> tracers_;
    std::vector<FeedLine> feed_;
    std::vector<net::ScoreLine> scores_;
    DirectX::XMFLOAT3 personal_{1.0f, 0.86f, 0.55f};
    uint8_t rounds_ = 1, round_ = 1;
    bool reduceFlashes_ = false;
    int replayEchoes_ = 0;
    mutable uint8_t lastGrenades_ = 0;  // to notice a pick-up
    mutable float pickupNote_ = 0;      // seconds the "+1 grenade" note stays
};

} // namespace at
