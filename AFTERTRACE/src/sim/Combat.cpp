#include "sim/Combat.h"

#include <algorithm>
#include <cmath>

namespace at {

namespace {

constexpr float kPi = 3.14159265f;

struct Defaults {
    const char* name;
    const char* key;
    WeaponDef def;
};
// Starting balance (GDD 5: Pulse Pistol balanced, Scatter Blaster close range, Rail Shooter slow and
// high impact). Overridden by tuning.cfg.
const Defaults kDefaults[kWeaponCount] = {
    {"Pulse Pistol", "pistol", {24, 0.28f, 12, 1.4f, 1, 0.4f, 80, 25, 50, 0.6f, 1.5f}},
    {"Scatter Blaster", "scatter", {11, 0.80f, 5, 2.0f, 9, 5.5f, 25, 6, 18, 0.25f, 1.0f}},
    {"Rail Shooter", "rail", {85, 1.25f, 4, 2.3f, 1, 0.0f, 150, 150, 150, 1.0f, 1.5f}},
};

// Small deterministic generator (same numbers on every PC).
uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float unit(uint32_t& state) {  // [0, 1)
    state = hash32(state + 0x9e3779b9u);
    return static_cast<float>(state >> 8) / 16777216.0f;
}

} // namespace

const char* weaponName(int w) { return w >= 0 && w < kWeaponCount ? kDefaults[w].name : "?"; }
const char* weaponShortName(int w) {
    static const char* const names[kWeaponCount] = {"Pistol", "Scatter", "Rail"};
    return w >= 0 && w < kWeaponCount ? names[w] : "?";
}
const char* weaponKey(int w) { return w >= 0 && w < kWeaponCount ? kDefaults[w].key : "?"; }

CombatParams CombatParams::fromConfig(const Config& c) {
    CombatParams p;
    for (int i = 0; i < kWeaponCount; ++i) {
        WeaponDef d = kDefaults[i].def;
        const std::string k = std::string("weapon.") + kDefaults[i].key + ".";
        auto f = [&](const char* name, float fallback) { return c.getFloat((k + name).c_str(), fallback); };
        d.damage = f("damage", d.damage);
        d.interval = std::max(0.05f, f("interval", d.interval));
        d.magazine = std::clamp(c.getInt((k + "magazine").c_str(), d.magazine), 1, 250);
        d.reload = std::max(0.1f, f("reload", d.reload));
        d.pellets = std::clamp(c.getInt((k + "pellets").c_str(), d.pellets), 1, 12);
        d.spreadDeg = std::clamp(f("spread_deg", d.spreadDeg), 0.0f, 30.0f);
        d.range = std::max(1.0f, f("range", d.range));
        d.falloffStart = f("falloff_start", d.falloffStart);
        d.falloffEnd = std::max(d.falloffStart, f("falloff_end", d.falloffEnd));
        d.falloffMin = std::clamp(f("falloff_min", d.falloffMin), 0.0f, 1.0f);
        d.headshot = std::max(1.0f, f("headshot", d.headshot));
        p.weapons[static_cast<size_t>(i)] = d;
    }
    p.health = std::clamp(c.getFloat("player.health", p.health), 1.0f, 250.0f);
    p.respawnDelay = std::max(0.0f, c.getFloat("player.respawn_delay", p.respawnDelay));
    p.spawnProtectionMax = std::max(0.0f, c.getFloat("combat.spawn_protection_max", p.spawnProtectionMax));
    p.assistWindow = std::max(0.0f, c.getFloat("score.assist_window_seconds", p.assistWindow));
    p.scoreElimination = std::clamp(c.getInt("score.elimination", p.scoreElimination), 0, 100);
    p.scoreAssist = std::clamp(c.getInt("score.assist", p.scoreAssist), 0, 100);
    p.scanCooldown = std::max(0.5f, c.getFloat("ability.pulse_scan.cooldown", p.scanCooldown));
    p.scanRadius = std::clamp(c.getFloat("ability.pulse_scan.radius", p.scanRadius), 1.0f, 100.0f);
    p.scanMinAge = std::max(0.0f, c.getFloat("ability.pulse_scan.min_echo_age", p.scanMinAge));
    p.scanMaxAge = std::max(p.scanMinAge + 0.25f, c.getFloat("ability.pulse_scan.max_echo_age", p.scanMaxAge));
    p.scanDuration = std::clamp(c.getFloat("ability.pulse_scan.duration", p.scanDuration), 0.2f, 10.0f);
    p.cloneCooldown = std::max(0.5f, c.getFloat("ability.phantom_clone.cooldown", p.cloneCooldown));
    p.cloneSeconds = std::clamp(c.getFloat("ability.phantom_clone.replay_seconds", p.cloneSeconds), 0.5f, 4.0f);
    p.grenadeRadius = std::clamp(c.getFloat("grenade.radius", p.grenadeRadius), 1.0f, 20.0f);
    p.grenadeDuration = std::clamp(c.getFloat("grenade.duration", p.grenadeDuration), 1.0f, 60.0f);
    p.grenadeThrowSpeed = std::clamp(c.getFloat("grenade.throw_speed", p.grenadeThrowSpeed), 2.0f, 60.0f);
    p.grenadeFuse = std::clamp(c.getFloat("grenade.fuse", p.grenadeFuse), 0.2f, 10.0f);
    p.grenadeRespawn = std::clamp(c.getFloat("grenade.respawn", p.grenadeRespawn), 1.0f, 600.0f);
    p.grenadeMax = std::clamp(c.getInt("grenade.max_carried", p.grenadeMax), 1, 9);
    p.swapTime = std::max(0.0f, c.getFloat("combat.swap_time", p.swapTime));
    p.directionJitterDeg = std::clamp(c.getFloat("combat.direction_jitter_deg", p.directionJitterDeg), 0.0f, 90.0f);
    return p;
}

float CombatParams::damageAt(int weapon, float distance) const {
    if (weapon < 0 || weapon >= kWeaponCount) return 0;
    const WeaponDef& d = weapons[static_cast<size_t>(weapon)];
    if (distance > d.range) return 0;
    float k = 1.0f;
    if (distance > d.falloffStart) {
        const float span = d.falloffEnd - d.falloffStart;
        const float t = span > 0.001f ? std::clamp((distance - d.falloffStart) / span, 0.0f, 1.0f) : 1.0f;
        k = 1.0f + (d.falloffMin - 1.0f) * t;
    }
    return d.damage * k;
}

void WeaponState::refill(const CombatParams& c) {
    for (size_t i = 0; i < 2; ++i) {
        const int w = std::min<int>(loadout[i], kWeaponCount - 1);
        ammo[i] = static_cast<uint8_t>(c.weapons[static_cast<size_t>(w)].magazine);
        reload[i] = 0;
    }
    cooldown = 0;
    swap = 0;
    shots = 0;
}

AbilityUse stepAbilities(AbilityState& a, bool wantScan, bool wantClone, bool alive, const CombatParams& c, float dt) {
    a.scan = std::max(0.0f, a.scan - dt);
    a.clone = std::max(0.0f, a.clone - dt);
    AbilityUse u;
    if (!alive) return u;
    if (wantScan && a.scan <= 0) {
        a.scan = c.scanCooldown;
        u.scan = true;
    }
    if (wantClone && a.clone <= 0) {
        a.clone = c.cloneCooldown;
        u.clone = true;
    }
    return u;
}

bool stepWeapons(WeaponState& w, const FireInput& in, bool alive, const CombatParams& c, float dt) {
    // The cooldown may dip one tick below zero so the leftover fraction carries into the next shot:
    // holding the trigger then fires at exactly the weapon's rate on average, not rounded up to ticks.
    w.cooldown = std::max(-dt, w.cooldown - dt);
    w.swap = std::max(0.0f, w.swap - dt);
    for (size_t i = 0; i < 2; ++i) {
        if (w.reload[i] <= 0) continue;
        w.reload[i] -= dt;
        if (w.reload[i] <= 0) {
            w.reload[i] = 0;
            w.ammo[i] = static_cast<uint8_t>(c.weapons[std::min<size_t>(w.loadout[i], kWeaponCount - 1)].magazine);
        }
    }
    if (!alive) return false;
    if (in.slot < 2 && in.slot != w.slot) {
        w.slot = in.slot;
        w.swap = c.swapTime;
    }
    const size_t s = w.slot;
    if (!in.fire || w.swap > 0 || w.cooldown > 0 || w.reload[s] > 0 || w.ammo[s] == 0) return false;
    const WeaponDef& d = c.weapons[std::min<size_t>(w.loadout[s], kWeaponCount - 1)];
    --w.ammo[s];
    w.cooldown = std::max(0.0f, w.cooldown + d.interval);
    ++w.shots;
    if (w.ammo[s] == 0) w.reload[s] = d.reload;  // empty: reload automatically
    return true;
}

Vec3 aimDirection(float yaw, float pitch) {
    return {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
}

uint32_t shotSeed(uint8_t player, uint16_t shot) { return hash32((static_cast<uint32_t>(player) << 16) | shot); }

void shotDirections(const WeaponDef& def, float yaw, float pitch, uint32_t seed, std::vector<Vec3>& out) {
    out.clear();
    const Vec3 f = aimDirection(yaw, pitch);
    const Vec3 r{std::cos(yaw), 0, -std::sin(yaw)};
    const Vec3 u{-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)};
    const float maxTan = std::tan(def.spreadDeg * kPi / 180.0f);
    uint32_t state = seed;
    for (int i = 0; i < def.pellets; ++i) {
        // Pellets spread evenly over the cone (sqrt for uniform area), first pellet of a multi-pellet
        // shot near the centre so the crosshair means something.
        float radius = std::sqrt(unit(state)) * maxTan;
        float angle = unit(state) * 2.0f * kPi;
        if (def.pellets > 1 && i == 0) radius *= 0.25f;
        Vec3 d = f + r * (std::cos(angle) * radius) + u * (std::sin(angle) * radius);
        out.push_back(normalize(d));
    }
}

float segmentBox(Vec3 a, Vec3 b, const AABB& o) {
    const Vec3 d = b - a;
    const float da[3] = {d.x, d.y, d.z};
    const float pa[3] = {a.x, a.y, a.z};
    const float mn[3] = {o.min.x, o.min.y, o.min.z};
    const float mx[3] = {o.max.x, o.max.y, o.max.z};
    float t0 = 0.0f, t1 = 1.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(da[axis]) < 1e-8f) {
            if (pa[axis] < mn[axis] || pa[axis] > mx[axis]) return -1;
            continue;
        }
        const float inv = 1.0f / da[axis];
        float tn = (mn[axis] - pa[axis]) * inv;
        float tf = (mx[axis] - pa[axis]) * inv;
        if (tn > tf) std::swap(tn, tf);
        t0 = std::max(t0, tn);
        t1 = std::min(t1, tf);
        if (t0 > t1) return -1;
    }
    return t0;
}

float raycastFraction(const CollisionWorld& world, Vec3 a, Vec3 b) {
    float best = 1.0f;
    for (const AABB& o : world.solids()) {
        const float t = segmentBox(a, b, o);
        if (t >= 0 && t < best) best = t;
    }
    return best;
}

} // namespace at
