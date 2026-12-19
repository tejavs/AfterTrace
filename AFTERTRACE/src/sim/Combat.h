#pragma once
// Weapons and shooting, shared by the host (authoritative hits and damage) and clients (prediction of
// ammo/reload/swap, and their own tracers). Everything here is a pure function of its inputs.
#include "core/Config.h"
#include "core/Math.h"
#include "sim/Collision.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace at {

enum class WeaponId : uint8_t { PulsePistol = 0, ScatterBlaster = 1, RailShooter = 2, Count = 3 };
constexpr int kWeaponCount = static_cast<int>(WeaponId::Count);
const char* weaponName(int weapon);   // "Pulse Pistol", ...
const char* weaponKey(int weapon);    // "pistol", "scatter", "rail" (tuning.cfg keys)
const char* weaponShortName(int weapon);  // "Pistol", "Scatter", "Rail"

// Balance values of one weapon (tuning.cfg "weapon.<key>." keys).
struct WeaponDef {
    float damage = 20;        // per pellet, before falloff
    float interval = 0.3f;    // seconds between shots
    int magazine = 10;        // shots per magazine (reloads automatically when empty, no reserve)
    float reload = 1.5f;      // seconds
    int pellets = 1;
    float spreadDeg = 0.5f;   // half-angle of the cone the pellets land in
    float range = 80;         // metres
    float falloffStart = 25;  // full damage up to here...
    float falloffEnd = 50;    // ...then linearly down to falloffMin at falloffEnd
    float falloffMin = 0.6f;
    float headshot = 1.5f;    // damage multiplier above the shoulders
};

// Combat rules (tuning.cfg "player.", "score." and "combat." keys) and the three weapons.
// Sent to clients at match start.
struct CombatParams {
    std::array<WeaponDef, kWeaponCount> weapons{};
    float health = 100;
    float respawnDelay = 3.0f;
    float spawnProtectionMax = 6.0f;  // protection also ends when the player shoots
    float assistWindow = 5.0f;
    float swapTime = 0.35f;
    float directionJitterDeg = 25.0f;  // the damage indicator is this rough (each way)
    int scoreElimination = 3;
    int scoreAssist = 1;
    // Abilities (tuning.cfg "ability." keys, GDD 6)
    float scanCooldown = 15.0f;
    float scanRadius = 15.0f;
    float scanMinAge = 0.75f;   // Pulse Scan never shows anything newer than this (s)
    float scanMaxAge = 4.0f;    // ...or older than this
    float scanDuration = 1.5f;  // how long the revealed echoes stay on screen (s)
    float cloneCooldown = 12.0f;
    float cloneSeconds = 3.0f;  // Phantom Clone replays this much of your movement
    // Snare Grenade (tuning.cfg "grenade." keys): picked up on the map, thrown with G. Its burst leaves a
    // zone: everyone inside is slowed (MoveParams::slowedSpeed) and shown live to everyone.
    float grenadeRadius = 5.0f;       // zone radius (m)
    float grenadeDuration = 8.0f;     // zone lifetime (s)
    float grenadeThrowSpeed = 16.0f;  // m/s
    float grenadeFuse = 2.5f;         // bursts on impact, or after this long in the air
    float grenadeRespawn = 25.0f;     // a picked-up grenade reappears on the map after this long (s)
    int grenadeMax = 2;               // most a player can carry

    static CombatParams fromConfig(const Config& c);
    float damageAt(int weapon, float distance) const;
};

// A player's weapons. Part of the predicted player state.
struct WeaponState {
    std::array<uint8_t, 2> loadout{0, 1};  // weapon ids picked in the lobby
    uint8_t slot = 0;                       // active slot
    std::array<uint8_t, 2> ammo{0, 0};
    std::array<float, 2> reload{0, 0};      // time left reloading each slot (reloads continue when holstered)
    float cooldown = 0;                     // until the next shot
    float swap = 0;                         // until the newly drawn weapon can fire
    uint16_t shots = 0;                     // shots fired this life (seeds the spread pattern)

    int weapon() const { return loadout[slot]; }
    void refill(const CombatParams& c);
};

// Ability cooldowns (seconds until ready). Part of the predicted player state.
struct AbilityState {
    float scan = 0;
    float clone = 0;
};
// Uses an ability if it is ready. Returns which ones fired this tick.
struct AbilityUse {
    bool scan = false;
    bool clone = false;
};
AbilityUse stepAbilities(AbilityState& a, bool wantScan, bool wantClone, bool alive, const CombatParams& c, float dt);

struct FireInput {
    bool fire = false;
    uint8_t slot = 0;  // wanted active slot
};

// Advances timers, swaps and fires. Returns true when a shot leaves the barrel this tick.
bool stepWeapons(WeaponState& w, const FireInput& in, bool alive, const CombatParams& c, float dt);

// Eye position and aim direction for a player.
Vec3 aimDirection(float yaw, float pitch);
// Directions of each pellet of shot number `shot` (deterministic: same on host and shooter).
void shotDirections(const WeaponDef& def, float yaw, float pitch, uint32_t seed, std::vector<Vec3>& out);
uint32_t shotSeed(uint8_t player, uint16_t shot);

// First solid hit along a->b: returns the fraction of the segment (1 = nothing hit).
float raycastFraction(const CollisionWorld& world, Vec3 a, Vec3 b);
// Ray vs box: entry fraction in [0,1] or -1.
float segmentBox(Vec3 a, Vec3 b, const AABB& box);

} // namespace at
