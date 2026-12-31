// Automated simulation tests. Runs movement scenarios in the real test arena with the
// shipped tuning values and checks the results. Exit code 0 = all passed.

#include "core/Config.h"
#include "sim/Collision.h"
#include "sim/Combat.h"
#include "sim/Echo.h"
#include "sim/Grenade.h"
#include "sim/Map.h"
#include "sim/Movement.h"
#include "sim/Progress.h"
#include "sim/Training.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

using namespace at;

namespace {

constexpr float kDt = 1.0f / 60.0f;
constexpr float kPi = 3.14159265f;

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const char* what, float value = 0) {
    ++g_checks;
    std::printf("  [%s] %s (value %.3f)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++g_failures;
}

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

struct Fixture {
    Config config;
    MapData map;
    CollisionWorld world;
    MoveParams params;

    bool load(const char* mapFile = "test_arena.map") {
        const std::string root = AT_SOURCE_DIR;
        config.load(widen(root + "/assets/config/tuning.cfg"));
        if (!loadMap(widen(root + "/assets/maps/" + mapFile), map)) return false;
        world.build(map.collisionBoxes());
        params = MoveParams::fromConfig(config);
        return true;
    }

    // Runs `seconds` of ticks; `inputFor` may change the input per tick.
    void run(PlayerState& s, float seconds, const std::function<MoveInput(int)>& inputFor,
             const std::function<void(const PlayerState&)>& observe = nullptr) {
        int ticks = static_cast<int>(seconds / kDt + 0.5f);
        for (int i = 0; i < ticks; ++i) {
            simulateMove(s, inputFor(i), world, params, kDt);
            if (observe) observe(s);
        }
    }
};

MoveInput walk(float yawDeg, bool jump = false) {
    MoveInput in;
    in.forward = 1;
    in.yaw = yawDeg * kPi / 180.0f;
    in.jump = jump;
    return in;
}

PlayerState startAt(float x, float y, float z) {
    PlayerState s;
    s.pos = {x, y, z};
    return s;
}

} // namespace

int main() {
    Fixture f;
    if (!f.load()) {
        std::printf("Could not load test arena\n");
        return 1;
    }
    std::printf("Arena: %zu solids, walk %.1f m/s, jump %.2f m/s, gravity %.1f\n",
                f.world.solids().size(), f.params.walkSpeed, f.params.jumpVelocity, f.params.gravity);

    {
        std::printf("Falls and lands on the floor\n");
        PlayerState s = startAt(-17, 3, -17);
        f.run(s, 1.5f, [](int) { return MoveInput{}; });
        check(s.grounded, "grounded after falling", s.pos.y);
        check(std::fabs(s.pos.y) < 0.01f, "feet at floor height 0", s.pos.y);
    }
    {
        std::printf("Outer wall blocks movement\n");
        PlayerState s = startAt(-15, 0, 0);
        f.run(s, 3.0f, [](int) { return walk(-90); });  // walk towards -X
        float expected = -20.0f + f.params.radius;
        check(std::fabs(s.pos.x - expected) < 0.01f, "stops at wall face", s.pos.x);
    }
    {
        std::printf("Reaches walking speed\n");
        PlayerState s = startAt(-17, 0, -17);
        s.grounded = true;
        f.run(s, 0.5f, [](int) { return walk(45); });
        check(std::fabs(lengthXZ(s.vel) - f.params.walkSpeed) < 0.05f, "speed equals walk speed",
              lengthXZ(s.vel));
    }
    {
        std::printf("Walks up the stairs onto the central platform\n");
        PlayerState s = startAt(0, 0, 9);
        s.grounded = true;
        f.run(s, 1.2f, [](int) { return walk(180); });  // walk towards -Z
        check(std::fabs(s.pos.y - 2.0f) < 0.01f, "standing on platform top (y = 2)", s.pos.y);
        check(s.pos.z < 4.0f && s.grounded, "on the platform, grounded", s.pos.z);
    }
    {
        std::printf("Walks down the other stairs without falling\n");
        PlayerState s = startAt(0, 2, 0);
        s.grounded = true;
        bool airborne = false;
        f.run(s, 1.5f, [](int) { return walk(180); },
              [&](const PlayerState& p) { airborne |= !p.grounded; });
        check(std::fabs(s.pos.y) < 0.01f, "back on the floor", s.pos.y);
        check(!airborne, "stayed grounded on every tick (no stair hopping)", airborne ? 1.f : 0.f);
    }
    {
        std::printf("Jump height matches v^2 / 2g\n");
        PlayerState s = startAt(-17, 0, 17);
        s.grounded = true;
        float peak = 0;
        f.run(s, 1.5f, [](int i) { MoveInput in; in.jump = (i == 0); return in; },
              [&](const PlayerState& p) { peak = std::max(peak, p.pos.y); });
        float expected = f.params.jumpVelocity * f.params.jumpVelocity / (2 * f.params.gravity);
        check(std::fabs(peak - expected) < 0.08f, "peak height", peak);
        check(s.grounded && std::fabs(s.pos.y) < 0.01f, "lands again", s.pos.y);
    }
    {
        std::printf("Crate (1.2 m) is too tall to walk over\n");
        PlayerState s = startAt(5, 0, -17);
        s.grounded = true;
        f.run(s, 2.0f, [](int) { return walk(0); });  // walk towards +Z into the crate
        check(s.pos.y < 0.01f, "still on the floor", s.pos.y);
        check(s.pos.z < -14.6f - f.params.radius + 0.01f, "stopped in front of crate", s.pos.z);
    }
    {
        std::printf("Running jump lands on top of the crate\n");
        PlayerState s = startAt(5, 0, -17.5f);
        s.grounded = true;
        s.vel = {0, 0, f.params.walkSpeed};
        bool landedOnCrate = false;
        f.run(s, 1.0f, [](int i) { return walk(0, i == 0); },
              [&](const PlayerState& p) {
                  landedOnCrate |= p.grounded && std::fabs(p.pos.y - 1.2f) < 0.01f;
              });
        check(landedOnCrate, "stood on crate top (y = 1.2)", landedOnCrate ? 1.f : 0.f);
    }
    {
        std::printf("High-speed movement cannot pass through a wall\n");
        PlayerState s = startAt(-15, 0, 0);
        s.vel = {-200, 0, 0};  // 3.3 m per tick
        s.grounded = true;
        MoveParams fast = f.params;
        fast.friction = 0;
        simulateMove(s, MoveInput{}, f.world, fast, kDt);
        simulateMove(s, MoveInput{}, f.world, fast, kDt);
        check(s.pos.x >= -20.0f + f.params.radius - 0.001f, "still inside the arena", s.pos.x);
    }
    {
        std::printf("Same inputs give identical results (needed for networking)\n");
        auto script = [](int i) { return walk(static_cast<float>(i % 360), i % 40 == 0); };
        PlayerState a = startAt(-17, 0, -17), b = startAt(-17, 0, -17);
        f.run(a, 5.0f, script);
        f.run(b, 5.0f, script);
        bool same = a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z;
        check(same, "deterministic", a.pos.x - b.pos.x);
        check(!f.world.overlapsAny(playerBox(a.pos, f.params)), "never ends inside geometry", 0);
    }

    {
        std::printf("Line of sight\n");
        check(!f.world.segmentBlocked({-15, 1.5f, -17}, {-15, 1.5f, -5}), "clear view across open floor", 0);
        check(f.world.segmentBlocked({0, 1.0f, -10}, {0, 1.0f, 10}), "central platform blocks a low view", 0);
        check(!f.world.segmentBlocked({0, 3.5f, -10}, {0, 3.5f, 10}), "...but not a view above it", 0);
        check(f.world.segmentBlocked({0, 1.5f, -19}, {0, 1.5f, -22}), "outer wall blocks", 0);
        check(!f.world.segmentBlocked({-15, 0.0f, -17}, {-15, 0.0f, -5}), "a line resting on the floor is not blocked", 0);
    }

    {
        std::printf("Echo recorder\n");
        EchoSettings es = EchoSettings::fromConfig(f.config);
        EchoRecorder rec;
        PlayerState s = startAt(-15.5f, 0, -17);
        f.run(s, 0.5f, [](int) { return MoveInput{}; });
        rec.reset(3, 0, s.pos);
        std::vector<Echo> out;
        uint32_t tick = 0;
        auto runEchoes = [&](float seconds, const std::function<MoveInput(int)>& inputFor) {
            int n = static_cast<int>(seconds / kDt + 0.5f);
            for (int i = 0; i < n; ++i) {
                ++tick;
                PlayerState before = s;
                MoveInput in = inputFor(i);
                simulateMove(s, in, f.world, f.params, kDt);
                rec.record(tick, before, s, in.yaw, in.jump && before.grounded && !s.grounded, es, out);
            }
        };
        // Walk 3 s north along the west corridor: about 20 m.
        const Vec3 walkStart = s.pos;
        runEchoes(3.0f, [](int) { return walk(0); });
        size_t moves = 0;
        bool spacingOk = true, pathOk = true;
        Vec3 last = walkStart;
        for (const Echo& e : out) {
            if (e.type != EchoType::Move) continue;
            ++moves;
            spacingOk = spacingOk && lengthXZ(e.pos - last) >= es.moveDistance - 0.01f;
            pathOk = pathOk && e.path.size() >= 2 && e.path.size() <= kMaxEchoPath && e.owner == 3;
            last = e.pos;
        }
        check(moves >= 4 && moves <= 7, "walking ~21 m leaves a movement echo every few metres", static_cast<float>(moves));
        check(spacingOk, "movement echoes are spaced by echo.move_distance", 0);
        check(pathOk, "each movement echo carries its trail", 0);

        // Jump in place: exactly one jump echo at the apex, stamped with the take-off tick.
        out.clear();
        runEchoes(0.5f, [](int) { return MoveInput{}; });
        uint32_t takeoff = tick + 1;
        runEchoes(1.5f, [](int i) { MoveInput in; in.jump = i == 0; return in; });
        size_t jumps = 0;
        for (const Echo& e : out) {
            if (e.type != EchoType::Jump) continue;
            ++jumps;
            check(e.tick == takeoff, "jump echo time = take-off time", static_cast<float>(e.tick) - takeoff);
            check(e.pos.y > 1.0f, "jump echo shown at the top of the arc", e.pos.y);
        }
        check(jumps == 1, "one jump makes exactly one jump echo", static_cast<float>(jumps));

        // Standing still still leaks a faint idle pulse every echo.idle_interval seconds.
        out.clear();
        runEchoes(11.0f, [](int) { return MoveInput{}; });
        size_t idles = 0;
        for (const Echo& e : out) idles += e.type == EchoType::Idle;
        check(idles == 2, "standing 11 s leaks 2 idle pulses (every 5 s)", static_cast<float>(idles));
        check(rec.history().size() <= static_cast<size_t>(es.historyWindow * 60) + 2, "history is capped to the window",
              static_cast<float>(rec.history().size()));
        check(es.delayTicks() == 120, "echo delay is 2.0 s (120 ticks)", static_cast<float>(es.delayTicks()));
    }

    std::printf("\nRuins Courtyard (kit pieces)\n");
    {
        Fixture r;
        const bool loaded = r.load("ruins_courtyard.map");
        check(loaded && r.map.pieces.size() > 500 && r.map.spawns.size() == 8, "ruins map loads with its kit",
              static_cast<float>(r.map.pieces.size()));
        int clear = 0;
        for (const SpawnPoint& sp : r.map.spawns) {
            Vec3 p{sp.pos.x, sp.pos.y, sp.pos.z};
            clear += !r.world.overlapsAny(playerBox(p, r.params));
        }
        check(clear == 8, "all 8 spawns are clear of geometry", static_cast<float>(clear));

        // Settle on the floor, then walk up the north stairs onto the raised centre (top 0.9 m).
        PlayerState s = startAt(0, 0.2f, 8.0f);
        r.run(s, 0.5f, [](int) { return MoveInput{}; });
        check(std::fabs(s.pos.y) < 0.01f && s.grounded, "stands on the floor", s.pos.y);
        r.run(s, 1.4f, [](int) { return walk(180); });
        check(std::fabs(s.pos.y - 0.9f) < 0.02f && s.pos.z < 3.6f, "walks up the stairs onto the centre", s.pos.y);

        // The outer wall cannot be jumped: run and jump at it for a while from the raised centre side.
        PlayerState w = startAt(12.0f, 0, 3.0f);
        r.run(w, 3.0f, [](int i) { return walk(90, i % 30 == 0); });
        check(w.pos.x < 17.7f, "outer wall stops the player", w.pos.x);

        // Line of sight: the window in the north-east ruin lets you see through; the wall beside it does not.
        const Vec3 eye{10.0f, 1.6f, 4.0f};
        check(!r.world.segmentBlocked(eye, Vec3{10.0f, 1.2f, 11.0f}), "window: line of sight passes", 0);
        check(r.world.segmentBlocked(eye, Vec3{8.6f, 1.2f, 11.0f}), "wall beside it: blocked", 0);
        // Over the waist-high broken wall.
        check(!r.world.segmentBlocked(Vec3{0, 1.6f, 13.0f}, Vec3{0, 1.4f, 8.0f}), "can see over a broken wall", 0);
        check(r.world.segmentBlocked(Vec3{0, 0.6f, 13.0f}, Vec3{0, 0.6f, 8.0f}), "crouch-height line is blocked", 0);
    }

    std::printf("\nStation Core (Modular SciFi MegaKit)\n");
    {
        Fixture r;
        const bool loaded = r.load("station_core.map");
        check(loaded && r.map.pieces.size() > 300 && r.map.spawns.size() == 8, "station map loads with its kit",
              static_cast<float>(r.map.pieces.size()));
        int clear = 0;
        for (const SpawnPoint& sp : r.map.spawns)
            clear += !r.world.overlapsAny(playerBox(Vec3{sp.pos.x, sp.pos.y, sp.pos.z}, r.params));
        check(clear == 8, "all 8 spawns are clear of geometry", static_cast<float>(clear));

        PlayerState s = startAt(0, 0.2f, 11.0f);
        r.run(s, 0.5f, [](int) { return MoveInput{}; });
        check(std::fabs(s.pos.y) < 0.01f && s.grounded, "stands on the floor", s.pos.y);
        r.run(s, 2.0f, [](int) { return walk(180); });
        check(std::fabs(s.pos.y - 2.0f) < 0.02f && s.pos.z < 5.5f, "walks up the north stairs onto the deck", s.pos.y);
        PlayerState ramp = startAt(11.0f, 0, 0);
        r.run(ramp, 2.0f, [](int) { return walk(270); });
        check(std::fabs(ramp.pos.y - 2.0f) < 0.02f && ramp.pos.x < 5.5f, "walks up the east ramp", ramp.pos.y);
        PlayerState side = startAt(9.0f, 0, 4.0f);
        r.run(side, 1.5f, [](int) { return walk(270); });
        check(side.pos.x > 6.0f && side.pos.y < 0.1f, "the deck side wall blocks", side.pos.x);
        PlayerState door = startAt(12.0f, 0, 7.0f);
        r.run(door, 1.5f, [](int) { return walk(0); });
        check(door.pos.z > 11.5f, "walks through the bunker doorway", door.pos.z);
        PlayerState wallRun = startAt(16.0f, 0, 6.0f);
        r.run(wallRun, 3.0f, [](int i) { return walk(90, i % 30 == 0); });
        check(wallRun.pos.x < 21.6f, "outer wall stops the player", wallRun.pos.x);
    }

    std::printf("\nNeon Rooftops (Cyberpunk Game Kit)\n");
    {
        Fixture r;
        const bool loaded = r.load("neon_rooftops.map");
        check(loaded && r.map.pieces.size() > 100 && r.map.spawns.size() == 8, "rooftops map loads with its kit",
              static_cast<float>(r.map.pieces.size()));
        int clear = 0, landed = 0;
        for (const SpawnPoint& sp : r.map.spawns) {
            clear += !r.world.overlapsAny(playerBox(Vec3{sp.pos.x, sp.pos.y, sp.pos.z}, r.params));
            PlayerState p = startAt(sp.pos.x, sp.pos.y + 0.1f, sp.pos.z);
            r.run(p, 0.5f, [](int) { return MoveInput{}; });
            landed += p.grounded && std::fabs(p.pos.y - sp.pos.y) < 0.05f;
        }
        check(clear == 8, "all 8 spawns are clear of geometry", static_cast<float>(clear));
        check(landed == 8, "every spawn stands on a roof", static_cast<float>(landed));

        // North roof -> bridge -> sunken centre roof.
        PlayerState s = startAt(4.85f, 0.1f, 14.0f);
        r.run(s, 2.5f, [](int) { return walk(180); });
        check(std::fabs(s.pos.y + 0.95f) < 0.03f && s.pos.z < 6.5f, "walks over a bridge down to the centre", s.pos.y);
        // North roof -> bridge -> raised corner roof.
        PlayerState c = startAt(6.0f, 0.1f, 14.55f);
        r.run(c, 2.5f, [](int) { return walk(90); });
        check(std::fabs(c.pos.y - 1.05f) < 0.03f && c.pos.x > 13.0f, "walks over a bridge up to a corner roof", c.pos.y);
        // Walking off the centre roof where there is no bridge: a long drop.
        PlayerState fall = startAt(5.0f, -0.9f, 0);
        r.run(fall, 2.0f, [](int) { return walk(90); });
        check(fall.pos.y < -8.0f, "walking off the edge falls", fall.pos.y);
    }

    std::printf("\nSnare Grenade\n");
    {
        Fixture r;
        const bool loaded = r.load("test_arena.map");
        const CombatParams c = CombatParams::fromConfig(r.config);
        check(loaded && r.map.pickups.size() == 5, "test arena has 5 pick-ups", static_cast<float>(r.map.pickups.size()));

        // Slowed: top speed drops to slowedSpeed x walk speed.
        PlayerState fast = startAt(-17, 0, 0), slow = startAt(-17, 0, 0);
        slow.slowed = true;
        r.run(fast, 1.0f, [](int) { return walk(90); });
        r.run(slow, 1.0f, [](int) { return walk(90); });
        const float vf = lengthXZ(fast.vel), vs = lengthXZ(slow.vel);
        check(std::fabs(vs - r.params.walkSpeed * r.params.slowedSpeed) < 0.15f && vf > r.params.walkSpeed - 0.15f,
              "inside a zone the top speed is slowed", vs);

        // A level throw from standing height lands on the floor a few metres ahead and bursts just above it.
        Vec3 pos, vel;
        grenadeThrow(Vec3{-17, 0, 0}, 1.5707963f, 0, r.params, c, r.world, pos, vel);
        GrenadeShot g{1, 0, pos, vel, 0};
        int ticks = 0;
        while (!stepGrenade(g, r.world, r.params, c, kDt) && ++ticks < 1000) {}
        check(g.pos.x > -12.0f && g.pos.x < -2.0f && g.pos.y > 0.0f && g.pos.y < 0.2f,
              "a level throw lands 5-15 m ahead, on the floor", g.pos.x + 17.0f);
        // Thrown at the outer wall from close by: bursts on the near side of it.
        grenadeThrow(Vec3{18, 0, 0}, 1.5707963f, 0, r.params, c, r.world, pos, vel);
        GrenadeShot w{2, 0, pos, vel, 0};
        ticks = 0;
        while (!stepGrenade(w, r.world, r.params, c, kDt) && ++ticks < 1000) {}
        check(w.pos.x < 20.0f && w.pos.x > 18.5f, "hits the wall and bursts in front of it", w.pos.x);
        // Fuse: thrown straight up it bursts in the air after grenadeFuse seconds.
        GrenadeShot up{3, 0, Vec3{0, 3, 0}, Vec3{0, 40, 0}, 0};
        ticks = 0;
        while (!stepGrenade(up, r.world, r.params, c, kDt) && ++ticks < 1000) {}
        check(std::fabs(ticks + 1 - c.grenadeFuse * 60) <= 1.0f, "the fuse bursts it in the air", static_cast<float>(ticks));

        SnareZone z;
        z.center = {0, 0.1f, 0};
        check(insideSnare(z, Vec3{4.5f, 0, 0}, c.grenadeRadius), "a player 4.5 m from the centre is inside", 4.5f);
        check(!insideSnare(z, Vec3{5.5f, 0, 0}, c.grenadeRadius), "...at 5.5 m outside", 5.5f);
        check(!insideSnare(z, Vec3{0, 5.0f, 0}, c.grenadeRadius), "...and 5 m above it outside", 5.0f);
    }

    {
        std::printf("Weapons\n");
        Config tuning;
        tuning.load(widen(std::string(AT_SOURCE_DIR) + "/assets/config/tuning.cfg"));
        const CombatParams c = CombatParams::fromConfig(tuning);
        const float dt = 1.0f / 60.0f;
        // Falloff: full damage up close, less far away; the scatter blaster is weak at range.
        check(c.damageAt(0, 5) == c.weapons[0].damage, "pistol: full damage at 5 m", c.damageAt(0, 5));
        check(c.damageAt(0, 60) < c.weapons[0].damage, "pistol: less damage at 60 m", c.damageAt(0, 60));
        const float scatterNear = c.damageAt(1, 4) * c.weapons[1].pellets, scatterFar = c.damageAt(1, 20) * c.weapons[1].pellets;
        check(scatterNear > c.damageAt(0, 4) * 2.0f, "scatter: far more damage than the pistol up close", scatterNear);
        check(scatterFar < scatterNear * 0.4f, "scatter: weak at 20 m", scatterFar);
        check(c.damageAt(1, c.weapons[1].range + 1) == 0, "scatter: nothing beyond its range", 0);
        check(c.damageAt(2, 60) >= 80, "rail: high impact at range", c.damageAt(2, 60));
        check(c.weapons[2].interval > 1.0f && c.weapons[2].magazine <= 5, "rail: slow, few shots (a miss is costly)",
              c.weapons[2].interval);

        // Fire rate, magazine and automatic reload.
        WeaponState w;
        w.loadout = {0, 2};
        w.refill(c);
        int shots = 0, ticks = 0;
        while (w.ammo[0] > 0 && ticks < 600) {
            shots += stepWeapons(w, {true, 0}, true, c, dt);
            ++ticks;
        }
        check(shots == c.weapons[0].magazine, "holding the trigger empties the magazine", static_cast<float>(shots));
        const float expectSeconds = (c.weapons[0].magazine - 1) * c.weapons[0].interval;
        check(std::fabs(ticks * dt - expectSeconds) < 2.5f * dt, "...at the weapon's fire rate", ticks * dt);
        check(w.reload[0] > 0, "empty magazine starts reloading by itself", w.reload[0]);
        check(!stepWeapons(w, {true, 0}, true, c, dt), "cannot fire while reloading", 0);
        // Swap to the other weapon mid-reload: the reload keeps going in the holster.
        stepWeapons(w, {false, 1}, true, c, dt);
        check(w.slot == 1 && w.swap > 0, "swapping takes a moment", w.swap);
        check(!stepWeapons(w, {true, 1}, true, c, dt), "cannot fire during the swap", 0);
        for (int i = 0; i < static_cast<int>(c.swapTime * 60) + 1; ++i) stepWeapons(w, {false, 1}, true, c, dt);
        check(stepWeapons(w, {true, 1}, true, c, dt), "fires after the swap", 0);
        for (int i = 0; i < static_cast<int>(c.weapons[0].reload * 60) + 2; ++i) stepWeapons(w, {false, 1}, true, c, dt);
        check(w.ammo[0] == c.weapons[0].magazine, "holstered weapon finished reloading", w.ammo[0]);
        check(!stepWeapons(w, {true, 1}, false, c, dt), "dead players cannot fire", 0);

        // Spread: deterministic, inside the cone, right pellet count.
        std::vector<Vec3> d1, d2;
        shotDirections(c.weapons[1], 0.7f, 0.1f, shotSeed(3, 17), d1);
        shotDirections(c.weapons[1], 0.7f, 0.1f, shotSeed(3, 17), d2);
        bool same = d1.size() == d2.size();
        for (size_t i = 0; same && i < d1.size(); ++i) same = length(d1[i] - d2[i]) < 1e-6f;
        check(static_cast<int>(d1.size()) == c.weapons[1].pellets, "scatter fires all its pellets", static_cast<float>(d1.size()));
        check(same, "same shot number gives the same pattern on every PC", 0);
        const Vec3 aim = aimDirection(0.7f, 0.1f);
        float worstDeg = 0;
        for (const Vec3& d : d1) worstDeg = std::max(worstDeg, std::acos(std::min(1.0f, dot(d, aim))) * 57.29578f);
        check(worstDeg <= c.weapons[1].spreadDeg + 0.01f, "pellets stay inside the spread cone", worstDeg);
        shotDirections(c.weapons[2], 0.7f, 0.1f, shotSeed(3, 18), d1);
        check(d1.size() == 1 && length(d1[0] - aim) < 1e-5f, "rail has no spread", 0);

        // Ability cooldowns.
        AbilityState ab;
        check(stepAbilities(ab, true, false, true, c, dt).scan, "Pulse Scan fires when ready", 0);
        check(!stepAbilities(ab, true, false, true, c, dt).scan, "...and not again during its cooldown", ab.scan);
        check(std::fabs(ab.scan - (c.scanCooldown - dt)) < 1e-4f, "scan cooldown counts down from 15 s", ab.scan);
        check(stepAbilities(ab, false, true, true, c, dt).clone && ab.clone == c.cloneCooldown, "Phantom Clone: 12 s cooldown", ab.clone);
        AbilityState dead;
        check(!stepAbilities(dead, true, true, false, c, dt).scan, "dead players cannot use abilities", 0);
        for (int i = 0; i < static_cast<int>(c.scanCooldown * 60) + 1; ++i) stepAbilities(ab, false, false, true, c, dt);
        check(stepAbilities(ab, true, false, true, c, dt).scan, "scan is ready again after its cooldown", 0);
        check(c.scanRadius == 15 && c.scanMinAge == 0.75f && c.cloneSeconds == 3, "GDD ability values from tuning.cfg", c.scanRadius);

        // Ray tests used for hits.
        const AABB box{{-0.35f, 0, 4.65f}, {0.35f, 1.8f, 5.35f}};
        check(std::fabs(segmentBox({0, 1, 0}, {0, 1, 10}, box) - 0.465f) < 1e-4f, "ray hits a player box at the front face", 0);
        check(segmentBox({2, 1, 0}, {2, 1, 10}, box) < 0, "ray beside the box misses", 0);
        Fixture ta;
        ta.load();
        check(raycastFraction(ta.world, {0, 1.6f, -17}, {0, 1.6f, 25}) < 1.0f, "shots stop at the central platform", 0);
    }

    std::printf("Levels and unlocks (browser version)\n");
    {
        check(Progress::levelOf(0) == 1 && Progress::levelOf(39) == 1 && Progress::levelOf(40) == 2, "level 2 comes at 40 XP");
        bool rising = true;
        for (int l = 2; l < 40; ++l) rising = rising && Progress::xpForLevel(l + 1) - Progress::xpForLevel(l) > Progress::xpForLevel(l) - Progress::xpForLevel(l - 1);
        check(rising, "every level takes a little longer");
        Progress p;
        int freeOutfits = 0, freeColors = 0;
        for (int i = 0; i < 11; ++i) freeOutfits += p.outfitUnlocked(i);
        for (int i = 0; i < 8; ++i) freeColors += p.colorUnlocked(i);
        check(freeOutfits == 3 && freeColors == 1, "a new player has 3 characters and 1 colour");
        int earned = 0;
        const auto got = p.finishMatch(false, 100, earned);
        check(earned == 70 && got.size() == 1 && got[0].level == 2, "the first match of the day unlocks something at once");
        p.finishMatch(true, 100, earned);
        check(earned == 50, "later matches pay without the daily extra");
        p.add(100000);
        bool all = true;
        for (int i = 0; i < 11; ++i) all = all && p.outfitUnlocked(i);
        for (int i = 0; i < 8; ++i) all = all && p.colorUnlocked(i);
        check(all && !p.next(), "everything can be unlocked");
    }
    std::printf("Training steps (browser version)\n");
    {
        Training t;
        t.begin();
        auto run = [&](Training::Seen s, float seconds) { for (float x = 0; x < seconds; x += 0.05f) t.update(s, 0.05f); };
        run({}, 5);
        check(t.step() == Training::Step::Move, "waits for the player to move");
        run({0.3f, 0.05f}, 1);
        check(t.step() == Training::Step::Echo && t.showTarget(), "then explains the echo and shows the target");
        run({0, 0, true}, 5);
        check(t.step() == Training::Step::Lead, "then asks to shoot ahead");
        run({}, 6);
        const bool hidden = !t.showTarget();
        run({}, 10);
        check(hidden && t.showTarget(), "helps again if nothing is hit");
        t.update({0, 0, false, true, true}, 0.05f);
        run({}, 4);
        check(t.finished(), "an elimination completes it");
    }

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
