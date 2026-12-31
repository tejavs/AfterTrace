// Automated network tests: a real host and real clients talking over ENet on localhost.
// Covers joining, lobby, version check, full lobby, ready flags, match start, host-authoritative
// movement with client prediction, prediction correction, return to lobby, discovery, and
// disconnect reasons. Exit code 0 = all passed.

#include "core/Config.h"
#include "net/Discovery.h"
#include "net/GameClient.h"
#include "net/HostServer.h"
#include "net/NetSystem.h"
#include "net/Prediction.h"
#include "sim/Map.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace at;
using namespace at::net;

namespace {

constexpr uint16_t kPort = 47710;
constexpr uint16_t kDiscoveryPort = 47711;
constexpr float kDt = 1.0f / 60.0f;

int g_failures = 0, g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// Services everything until `done` returns true or the timeout passes.
bool pumpUntil(HostServer* host, std::vector<GameClient*> clients, double timeout, const std::function<bool()>& done) {
    double until = nowSeconds() + timeout;
    while (nowSeconds() < until) {
        if (host) host->service();
        for (GameClient* c : clients) c->service();
        if (done()) return true;
        Sleep(1);
    }
    return done();
}

// A test client that predicts its own movement like the real game does.
struct TestPlayer {
    GameClient client;
    Predictor predictor;
    MapData map;
    CollisionWorld world;
    uint32_t nextSeq = 1;
    float yaw = 0;
    float pitch = 0;

    bool beginMatch(const MatchStart& m, float walkSpeedScale = 1.0f) {
        std::string root = AT_SOURCE_DIR;
        if (!loadMap(widen(root + "/assets/maps/" + m.mapFile), map)) return false;
        world.build(map.collisionBoxes());
        MoveParams p = m.params;
        p.walkSpeed *= walkSpeedScale;  // deliberately wrong prediction to force corrections
        predictor.setWorld(&world, p, m.combat);
        PlayerState s;
        s.pos = m.spawnPos;
        s.weapons.loadout = m.loadout;
        s.weapons.refill(m.combat);
        predictor.reset(s, nextSeq);
        yaw = m.spawnYaw;
        return true;
    }
    void step(bool walk, bool jump, bool fire = false) {
        InputCmd cmd;
        cmd.seq = nextSeq++;
        cmd.yaw = yaw;
        cmd.pitch = pitch;
        cmd.forward = walk ? 1 : 0;
        cmd.buttons = static_cast<uint8_t>((jump ? kButtonJump : 0) | (fire ? kButtonFire : 0));
        predictor.predict(cmd, kDt);
        client.sendInput(cmd);
    }
    Snapshot last;  // the latest snapshot received
    void receive() {
        Snapshot s;
        if (client.takeSnapshot(s)) {
            predictor.setSnares(s.snares);
            predictor.reconcile(s.ackSeq, s.self, kDt);
            last = s;
        }
    }
};

} // namespace

int main() {
    NetSystem net;
    if (!net.init()) {
        std::printf("ENet init failed\n");
        return 1;
    }
    const std::string root = AT_SOURCE_DIR;
    Config config;
    config.load(widen(root + "/assets/config/tuning.cfg"));
    const MoveParams params = MoveParams::fromConfig(config);
    const EchoSettings echoSettings = EchoSettings::fromConfig(config);

    HostServer host;
    HostSettings hs;
    hs.port = kPort;
    hs.discoveryPort = kDiscoveryPort;
    hs.maxPlayers = 3;
    hs.hostName = "Hosty";
    std::string error;

    std::printf("Host starts\n");
    check(host.start(hs, error), "host session opens its port");

    std::printf("Two players join the lobby\n");
    TestPlayer alice, bob;
    alice.client.setOutfit(4);  // picked before joining: travels with Hello
    check(alice.client.connect("127.0.0.1", kPort, "Alice", error), "Alice connect call");
    check(bob.client.connect("127.0.0.1", kPort, "  Hosty  ", error), "Bob connect call (same name as host)");
    bool joined = pumpUntil(&host, {&alice.client, &bob.client}, 3.0, [&] {
        return alice.client.state() == GameClient::State::Lobby && bob.client.state() == GameClient::State::Lobby &&
               alice.client.lobby().players.size() == 3 && bob.client.lobby().players.size() == 3;
    });
    check(joined, "both reach the lobby and see 3 players");
    check(host.lobby().players.size() == 3, "host lobby lists 3 players");
    bool renamed = false;
    for (const LobbyPlayer& p : host.lobby().players) renamed |= p.name == "Hosty (2)";
    check(renamed, "duplicate name made unique (\"Hosty (2)\")");

    std::printf("Character outfits\n");
    auto outfitIn = [](const LobbyInfo& l, const std::string& name) {
        for (const LobbyPlayer& p : l.players)
            if (p.name == name) return static_cast<int>(p.outfit);
        return -1;
    };
    check(outfitIn(bob.client.lobby(), "Alice") == 4, "outfit chosen before joining reaches the others");
    bob.client.setOutfit(7);
    host.setLocalOutfit(9);
    check(pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
              return outfitIn(alice.client.lobby(), "Hosty (2)") == 7 && outfitIn(alice.client.lobby(), "Hosty") == 9;
          }),
          "outfit changes in the lobby (client and host) reach everyone");

    std::printf("Rejections\n");
    {
        GameClient wrongVersion;
        wrongVersion.connect("127.0.0.1", kPort, "Old", error, 12345);
        pumpUntil(&host, {&wrongVersion}, 3.0, [&] { return wrongVersion.state() == GameClient::State::Disconnected; });
        check(wrongVersion.reason() == DisconnectReason::VersionMismatch, "different build is refused (version mismatch)");

        GameClient fourth;
        fourth.connect("127.0.0.1", kPort, "Late", error);
        pumpUntil(&host, {&fourth}, 3.0, [&] { return fourth.state() == GameClient::State::Disconnected; });
        check(fourth.reason() == DisconnectReason::LobbyFull, "4th player refused when max is 3 (lobby full)");
    }

    std::printf("Discovery\n");
    {
        DiscoveryBrowser browser;
        browser.start(kDiscoveryPort);
        bool found = pumpUntil(&host, {}, 3.0, [&] {
            browser.service(nowSeconds());
            for (const DiscoveredSession& s : browser.sessions())
                if (s.advert.gamePort == kPort) return true;
            return false;
        });
        check(found, "LAN discovery finds the host");
        if (found) {
            const DiscoveredSession& s = browser.sessions().front();
            check(s.advert.sessionName == "Hosty's game" && s.compatible && s.advert.players == 3,
                  "advert has session name, player count and matching build");
        }
    }

    std::printf("Ready check\n");
    check(!host.allClientsReady(), "not ready before players press Ready");
    alice.client.setReady(true);
    bob.client.setReady(true);
    check(pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return host.allClientsReady(); }),
          "all ready after both press Ready");

    std::printf("Match start\n");
    const CombatParams combat = CombatParams::fromConfig(config);
    check(host.startMatch("test_arena.map", widen(root + "/assets/maps/test_arena.map"), params, echoSettings, combat,
                          false, error),
          "host starts the match");
    MatchStart ma, mb;
    bool started = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
        static bool a = false, b = false;
        a = a || alice.client.takeMatchStart(ma);
        b = b || bob.client.takeMatchStart(mb);
        return a && b;
    });
    check(started, "both clients receive StartMatch");
    check(ma.mapHash == mb.mapHash && ma.mapHash != 0, "map checksum sent");
    check(length(ma.spawnPos - mb.spawnPos) > 1.0f, "players get different spawn points");
    check(alice.beginMatch(ma) && bob.beginMatch(mb, 1.5f), "clients load the map");

    std::printf("Movement: host simulates, clients predict\n");
    const Vec3 aliceStart = alice.predictor.state().pos;
    // Echo bookkeeping: every echo a client receives must already be at least echo.delay old.
    std::vector<Echo> bobSaw, hostLocal;
    bool echoTooEarly = false;
    auto collectEchoes = [&] {
        for (Echo& e : bob.client.takeEchoes()) {
            if (host.serverTick() < e.dueTick || e.dueTick - e.tick < echoSettings.delayTicks()) echoTooEarly = true;
            bobSaw.push_back(std::move(e));
        }
        alice.client.takeEchoes();
        for (Echo& e : host.takeLocalEchoes()) hostLocal.push_back(std::move(e));
    };
    uint32_t firstAliceEchoTick = 0;
    for (int t = 0; t < 180; ++t) {
        alice.step(true, t == 60);
        bob.step(t % 50 < 30, false);
        host.service();
        host.tick(kDt);
        alice.client.service();
        bob.client.service();
        alice.receive();
        bob.receive();
        collectEchoes();
        if (!firstAliceEchoTick)
            for (const Echo& e : bobSaw)
                if (e.owner == alice.client.localId()) firstAliceEchoTick = host.serverTick();
        Sleep(1);
    }
    // Let the last commands, snapshots and echoes arrive.
    for (int t = 0; t < 200; ++t) {
        host.service();
        host.tick(kDt);
        alice.client.service();
        bob.client.service();
        alice.receive();
        bob.receive();
        collectEchoes();
        Sleep(2);
    }
    Snapshot ha = host.snapshotFor(alice.client.localId());
    Snapshot hb = host.snapshotFor(bob.client.localId());
    float aliceMoved = lengthXZ(ha.self.pos - aliceStart);
    std::printf("  Alice moved %.2f m, host/client difference %.6f m, corrections %u\n", aliceMoved,
                length(ha.self.pos - alice.predictor.state().pos), alice.predictor.corrections());
    check(aliceMoved > 5.0f, "host moved Alice according to her inputs");
    check(ha.ackSeq == alice.nextSeq - 1, "host applied every one of Alice's commands");
    check(length(ha.self.pos - alice.predictor.state().pos) < 1e-4f, "Alice's prediction matches the host exactly");
    check(alice.predictor.corrections() == 0, "correct prediction needs no corrections");
    std::printf("  Bob (deliberately mispredicting): corrections %u, final difference %.6f m\n",
                bob.predictor.corrections(), length(hb.self.pos - bob.predictor.state().pos));
    check(bob.predictor.corrections() > 0, "wrong prediction is detected");
    check(length(hb.self.pos - bob.predictor.state().pos) < 1e-3f, "...and corrected to the host's position");

    std::printf("Echoes\n");
    {
        size_t aliceMoves = 0, aliceJumps = 0;
        bool idsUnique = true;
        for (size_t i = 0; i < bobSaw.size(); ++i) {
            const Echo& e = bobSaw[i];
            if (e.owner == alice.client.localId()) {
                aliceMoves += e.type == EchoType::Move;
                aliceJumps += e.type == EchoType::Jump;
            }
            for (size_t j = 0; j < i; ++j) idsUnique = idsUnique && bobSaw[j].id != e.id;
        }
        std::printf("  Bob received %zu echoes (%zu of Alice's movement, %zu jumps); first after %u ticks\n",
                    bobSaw.size(), aliceMoves, aliceJumps, firstAliceEchoTick);
        check(aliceMoves >= 3, "Bob receives Alice's movement echoes");
        check(aliceJumps == 1, "Bob receives Alice's jump echo");
        check(!echoTooEarly, "no echo reaches a client before it is 2.0 s old");
        check(firstAliceEchoTick >= echoSettings.delayTicks(), "nothing of Alice's arrives in the first 2 s of the match");
        check(idsUnique, "each echo arrives once");
        check(hostLocal.size() == bobSaw.size(), "host screen gets the same echoes as clients");

        EchoSettings changed = echoSettings;
        changed.delay = 3.0f;
        changed.maxActive = 2;
        host.setEchoSettings(changed);
        EchoSettings got;
        bool told = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return bob.client.takeEchoSettings(got); });
        check(told && got.delay == 3.0f && got.maxActive == 2, "live echo tuning reaches clients");
        host.setEchoSettings(echoSettings);
    }

    std::printf("Debug live positions are off by default\n");
    {
        Snapshot s = host.snapshotFor(alice.client.localId());
        check(s.others.empty(), "snapshots carry no opponent positions");
    }

    std::printf("Back to lobby\n");
    host.returnToLobby();
    bool backA = false, backB = false;
    pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
        backA = backA || alice.client.takeReturnToLobby();
        backB = backB || bob.client.takeReturnToLobby();
        return backA && backB;
    });
    check(backA && backB, "clients told to return to lobby");
    check(alice.client.state() == GameClient::State::Lobby, "client state is Lobby again");
    pumpUntil(&host, {&alice.client, &bob.client}, 1.0, [&] { return false; });
    check(!host.allClientsReady(), "ready flags reset for the next match");

    std::printf("Combat over the network\n");
    {
        host.setLocalLoadout({2, 0});  // host: Rail Shooter first
        bool loadoutSeen = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
            for (const LobbyPlayer& p : bob.client.lobby().players)
                if (p.id == HostServer::kLocalId && p.loadout[0] == 2 && p.loadout[1] == 0) return true;
            return false;
        });
        check(loadoutSeen, "host's weapon choice reaches the lobby");
        alice.client.setReady(true);
        bob.client.setReady(true);
        pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return host.allClientsReady(); });
        check(host.startMatch("test_arena.map", widen(root + "/assets/maps/test_arena.map"), params, echoSettings,
                              combat, false, error),
              "second match starts");
        MatchStart a2, b2;
        bool got = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
            static bool a = false, b = false;
            a = a || alice.client.takeMatchStart(a2);
            b = b || bob.client.takeMatchStart(b2);
            return a && b;
        });
        check(got && alice.beginMatch(a2) && bob.beginMatch(b2), "clients begin the second match");
        check(a2.combat.weapons[2].damage == combat.weapons[2].damage && a2.loadout[0] == 0 && a2.loadout[1] == 1,
              "match start carries weapon balance and loadout");
        const uint8_t aliceId = alice.client.localId(), bobId = bob.client.localId();
        const Vec3 hostPos = host.matchStartFor(HostServer::kLocalId).spawnPos;
        const float eye = params.eyeHeight;

        uint32_t hostSeq = 1000000;
        float hostYaw = 0, hostPitch = 0;
        bool hostFire = false;
        std::vector<DamageInfo> bobDamage;
        std::vector<uint8_t> aliceHits, aliceDealt;
        std::vector<KillInfo> aliceKills, bobKills;
        std::vector<Echo> aliceEchoes;
        auto run = [&](int ticks, const std::function<void(int)>& each) {
            for (int t = 0; t < ticks; ++t) {
                if (each) each(t);
                InputCmd hc;
                hc.seq = hostSeq++;
                hc.yaw = hostYaw;
                hc.pitch = hostPitch;
                hc.buttons = hostFire ? kButtonFire : 0;
                host.submitLocalInput(hc);
                host.service();
                host.tick(kDt);
                alice.client.service();
                bob.client.service();
                alice.receive();
                bob.receive();
                for (DamageInfo& d : bob.client.takeDamage()) bobDamage.push_back(d);
                for (HitConfirm& h : alice.client.takeHitConfirms()) {
                    aliceHits.push_back(h.flags);
                    aliceDealt.push_back(h.damage);
                }
                for (KillInfo& k : alice.client.takeKills()) aliceKills.push_back(k);
                for (KillInfo& k : bob.client.takeKills()) bobKills.push_back(k);
                for (Echo& e : alice.client.takeEchoes()) aliceEchoes.push_back(std::move(e));
                bob.client.takeEchoes();
                host.takeLocalEchoes();
                Sleep(1);
            }
        };
        auto aimAt = [&](Vec3 from, Vec3 to, float& yaw, float& pitch) {
            const Vec3 d = to - from;
            yaw = std::atan2(d.x, d.z);
            pitch = std::atan2(d.y, lengthXZ(d));
        };
        auto health = [&](uint8_t id) { return static_cast<int>(host.snapshotFor(id).health); };

        const Vec3 bobChest = b2.spawnPos + Vec3{0, 1.1f, 0};
        aimAt(alice.predictor.state().pos + Vec3{0, eye, 0}, bobChest, alice.yaw, alice.pitch);
        bob.pitch = 1.2f;  // Bob looks at the sky
        run(1, [&](int) { alice.step(false, false, true); });  // Alice shoots spawn-protected Bob
        run(30, [&](int) { alice.step(false, false); bob.step(false, false); });
        check(health(bobId) == 100, "spawn protection: the first hit does nothing");
        check(aliceHits.size() == 1 && aliceHits[0] == 8, "...and the shooter is told the target was protected");
        check(aliceDealt.size() == 1 && aliceDealt[0] == 0, "...with no damage dealt");
        aliceHits.clear();
        aliceDealt.clear();
        check(!host.snapshotFor(aliceId).spawnProtected, "shooting ends the shooter's spawn protection");
        check(host.snapshotFor(bobId).spawnProtected, "the victim is still protected");

        run(1, [&](int) { bob.step(false, false, true); });  // Bob fires into the sky
        run(30, [&](int) { alice.step(false, false); bob.step(false, false); });
        check(!host.snapshotFor(bobId).spawnProtected, "Bob's protection ends when he fires");
        const int bobAmmo = bob.predictor.state().weapons.ammo[0];
        check(bobAmmo == combat.weapons[0].magazine - 1, "a shot uses one round (predicted on the client)");
        check(host.snapshotFor(bobId).self.weapons.ammo[0] == bobAmmo, "host agrees about Bob's ammo");

        run(1, [&](int) { alice.step(false, false, true); });  // Alice hits Bob for real
        run(30, [&](int) { alice.step(false, false); bob.step(false, false); });
        const float dist = length(bobChest - (a2.spawnPos + Vec3{0, eye, 0}));
        const int expected = 100 - static_cast<int>(std::floor(combat.damageAt(0, dist)));
        std::printf("  Alice -> Bob at %.1f m: Bob health %d (expected about %d)\n", dist, health(bobId), expected);
        check(std::abs(health(bobId) - expected) <= 1, "pistol damage with distance falloff");
        check(bobDamage.size() == 1 && bobDamage[0].health == health(bobId), "Bob is told he was hit");
        if (!bobDamage.empty()) {
            float yawToAlice = 0, unused = 0;
            aimAt(b2.spawnPos, a2.spawnPos, yawToAlice, unused);
            const float err = std::fabs(std::remainder(bobDamage[0].fromYaw - yawToAlice, 6.2831853f)) * 57.29578f;
            std::printf("  damage direction error %.1f degrees (limit %.0f)\n", err, combat.directionJitterDeg);
            check(err <= combat.directionJitterDeg + 0.5f, "damage direction is roughly right");
            check(bobDamage[0].attacker == 255, "a non-fatal hit does not name the attacker");
        }
        check(aliceHits.size() == 1 && (aliceHits[0] & 2) == 0, "Alice gets a hit (not kill) confirmation");
        check(aliceDealt.size() == 1 && !bobDamage.empty() && aliceDealt[0] == bobDamage[0].amount,
              "...carrying the damage Bob took");

        {
            // A client shooting the host's own player (reported from a LAN test: the host could not be hit).
            hostPitch = 1.2f;  // the host fires into the sky to end its spawn protection
            hostFire = true;
            run(1, nullptr);
            hostFire = false;
            hostPitch = 0;
            run(90, [&](int) { alice.step(false, false); bob.step(false, false); });  // rail cooldown
            std::vector<DamageInfo> hostDamage;
            std::vector<uint8_t> bobHits;
            host.takeLocalDamage();
            aimAt(bob.predictor.state().pos + Vec3{0, eye, 0}, hostPos + Vec3{0, 1.1f, 0}, bob.yaw, bob.pitch);
            run(1, [&](int) { bob.step(false, false, true); });
            run(30, [&](int) {
                alice.step(false, false);
                bob.step(false, false);
                for (DamageInfo& d : host.takeLocalDamage()) hostDamage.push_back(d);
                for (HitConfirm& h : bob.client.takeHitConfirms()) bobHits.push_back(h.flags);
            });
            std::printf("  Bob -> host: host health %d, %zu damage events, hit flags %d\n", health(HostServer::kLocalId),
                        hostDamage.size(), bobHits.empty() ? -1 : bobHits[0]);
            check(health(HostServer::kLocalId) < 100 && hostDamage.size() == 1, "a client can damage the host");
            check(bobHits.size() == 1 && (bobHits[0] & 1), "...and gets a hit confirmation");
            bob.pitch = 1.2f;
        }
        aimAt(hostPos + Vec3{0, eye, 0}, bobChest, hostYaw, hostPitch);
        hostFire = true;
        run(1, nullptr);  // the host's rail finishes Bob
        hostFire = false;
        run(40, [&](int) { alice.step(false, false); bob.step(false, false); });
        Snapshot bs = host.snapshotFor(bobId);
        check(!bs.self.alive && bs.respawnTicks > 0, "Bob is eliminated and waits to respawn");
        check(bobKills.size() == 1 && aliceKills.size() == 1, "everyone hears about the elimination");
        if (!aliceKills.empty()) {
            const KillInfo& k = aliceKills[0];
            check(k.killer == HostServer::kLocalId && k.victim == bobId && k.weapon == 2, "kill: host, Bob, Rail Shooter");
            check(k.assists.size() == 1 && k.assists[0] == aliceId, "Alice gets the assist");
            const Vec3 toHost = hostPos - k.pos;
            const float yawErr = std::fabs(std::remainder(k.yaw - std::atan2(toHost.x, toHost.z), 6.2831853f));
            check(length(k.pos - bob.predictor.state().pos) < 0.5f && yawErr < 0.05f,
                  "the kill says where Bob fell, body facing the killer");
        }
        int hostScore = -1, aliceScore = -1, aliceAssists = -1, bobDeaths = -1;
        for (const ScoreLine& l : alice.client.scores()) {
            if (l.id == HostServer::kLocalId) hostScore = l.score;
            if (l.id == aliceId) { aliceScore = l.score; aliceAssists = l.assists; }
            if (l.id == bobId) bobDeaths = l.deaths;
        }
        check(hostScore == combat.scoreElimination && aliceAssists == 1 && aliceScore == combat.scoreAssist && bobDeaths == 1,
              "scores: elimination, assist counted (worth score.assist), a death");
        check(!bob.predictor.state().alive, "Bob's own prediction knows he is down");
        const Vec3 deadAt = bob.predictor.state().pos;
        run(20, [&](int) { bob.step(true, true, true); });
        check(lengthXZ(bob.predictor.state().pos - deadAt) < 0.01f, "a dead player cannot move");

        run(150, [&](int) { alice.step(false, false); bob.step(false, false); });
        bs = host.snapshotFor(bobId);
        check(bs.self.alive && bs.health == 100 && bs.spawnProtected, "Bob respawns after 3 s with full health");
        check(bs.self.weapons.ammo[0] == combat.weapons[0].magazine, "...and full magazines");
        check(bob.predictor.state().alive, "Bob's client sees the respawn");

        size_t shots = 0, damages = 0, fatal = 0;
        for (const Echo& e : aliceEchoes) {
            if (e.type == EchoType::Shot && e.owner == HostServer::kLocalId && e.detail == 2 && e.path.size() == 2) ++shots;
            if (e.type == EchoType::Damage && e.owner == bobId) {
                ++damages;
                fatal += e.detail;
            }
        }
        check(shots == 2, "the host's rail shots (sky, kill) becomes a shot echo with a tracer");
        check(damages == 2 && fatal == 1, "both hits on Bob become damage echoes, one marked fatal");

        // Empty magazine: auto reload.
        for (int i = 0; i < combat.weapons[0].magazine + 2; ++i) {
            run(1, [&](int) { bob.step(false, false, true); });
            run(static_cast<int>(combat.weapons[0].interval * 60) + 1, [&](int) { bob.step(false, false); });
        }
        const WeaponState& w = host.snapshotFor(bobId).self.weapons;
        check(w.ammo[0] == 0 && w.reload[0] > 0, "an empty magazine reloads automatically");
        run(static_cast<int>(combat.weapons[0].reload * 60) + 10, [&](int) { bob.step(false, false); });
        check(host.snapshotFor(bobId).self.weapons.ammo[0] == combat.weapons[0].magazine, "...and is full afterwards");
        check(length(host.snapshotFor(bobId).self.pos - bob.predictor.state().pos) < 1e-4f &&
                  host.snapshotFor(bobId).self.weapons.ammo == bob.predictor.state().weapons.ammo,
              "Bob's prediction of his weapons matches the host");
        host.returnToLobby();
        pumpUntil(&host, {&alice.client, &bob.client}, 1.0, [&] { return false; });
    }

    std::printf("Abilities\n");
    {
        alice.client.setReady(true);
        bob.client.setReady(true);
        pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return host.allClientsReady(); });
        check(host.startMatch("test_arena.map", widen(root + "/assets/maps/test_arena.map"), params, echoSettings,
                              combat, false, error),
              "third match starts");
        MatchStart a3, b3;
        bool got = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
            static bool a = false, b = false;
            a = a || alice.client.takeMatchStart(a3);
            b = b || bob.client.takeMatchStart(b3);
            return a && b;
        });
        check(got && alice.beginMatch(a3) && bob.beginMatch(b3), "clients begin the third match");
        check(a3.combat.scanRadius == combat.scanRadius && a3.combat.cloneSeconds == combat.cloneSeconds,
              "match start carries ability settings");
        const uint8_t bobId = bob.client.localId();
        const Vec3 hostStart = host.matchStartFor(HostServer::kLocalId).spawnPos;

        uint32_t hostSeq = 2000000;
        float hostYaw = 1.5707963f;  // east, towards Bob's side
        bool hostWalk = false;
        uint8_t hostButtons = 0;
        std::vector<ScanResult> scans;
        std::vector<Echo> aliceEchoes;
        auto run = [&](int ticks, const std::function<void(int)>& each) {
            for (int t = 0; t < ticks; ++t) {
                if (each) each(t);
                InputCmd hc;
                hc.seq = hostSeq++;
                hc.yaw = hostYaw;
                hc.forward = hostWalk ? 1 : 0;
                hc.buttons = hostButtons;
                hostButtons = 0;
                host.submitLocalInput(hc);
                host.service();
                host.tick(kDt);
                alice.client.service();
                bob.client.service();
                alice.receive();
                bob.receive();
                for (ScanResult& r : host.takeLocalScans()) scans.push_back(std::move(r));
                for (Echo& e : alice.client.takeEchoes()) aliceEchoes.push_back(std::move(e));
                bob.client.takeEchoes();
                host.takeLocalEchoes();
                Sleep(1);
            }
        };
        auto bobStep = [&](bool walk, uint8_t buttons = 0) {
            InputCmd cmd;
            cmd.seq = bob.nextSeq++;
            cmd.yaw = bob.yaw;
            cmd.forward = walk ? 1 : 0;
            cmd.buttons = buttons;
            bob.predictor.predict(cmd, kDt);
            bob.client.sendInput(cmd);
        };

        // Bob runs west for 2 s while the host walks east for 1.5 s, then Bob uses Phantom Clone.
        bob.yaw = -1.5707963f;
        hostWalk = true;
        run(120, [&](int t) {
            bobStep(true);
            alice.step(false, false);
            if (t == 90) hostWalk = false;
        });
        run(20, [&](int) { bobStep(false); alice.step(false, false); });  // let Bob's commands land
        const Vec3 bobAt = host.snapshotFor(bobId).self.pos;
        const float bobRan = lengthXZ(bobAt - b3.spawnPos);
        run(1, [&](int) { bobStep(false, kButtonClone); alice.step(false, false); });
        run(10, [&](int) { bobStep(false); alice.step(false, false); });
        Vec3 cloneAt;
        check(host.clonePosition(bobId, cloneAt), "Phantom Clone starts");
        check(lengthXZ(cloneAt - bobAt) < 1.0f, "...from where Bob stands");
        const float cloneCooldown = host.snapshotFor(bobId).self.abilities.clone;
        check(cloneCooldown > combat.cloneCooldown - 1.0f, "clone goes on cooldown");

        // 1 s later the host scans (Bob is about 12 m away).
        run(50, [&](int) { bobStep(false); alice.step(false, false); });
        const uint32_t scanTick = host.serverTick() + 1;
        hostButtons = kButtonScan;
        run(1, [&](int) { bobStep(false); alice.step(false, false); });
        check(scans.size() == 1, "Pulse Scan returns a result to the scanner");
        if (!scans.empty()) {
            const ScanResult& r = scans[0];
            size_t bobReal = 0, bobFake = 0;
            bool tooNew = false, tooFar = false;
            const uint32_t minAge = static_cast<uint32_t>(combat.scanMinAge * 60 + 0.5f);
            for (const Echo& e : r.echoes) {
                if (e.tick + minAge > r.tick) tooNew = true;
                if (length(e.pos + Vec3{0, 0.9f, 0} - (r.origin + Vec3{0, 0.9f, 0})) > combat.scanRadius + 0.01f) tooFar = true;
                for (const Vec3& p : e.path)
                    if (length(p - r.origin) > combat.scanRadius + 0.01f) tooFar = true;
                if (e.owner == bobId && e.type == EchoType::Move) (e.detail == 1 ? bobFake : bobReal) += 1;
            }
            std::printf("  scan at tick %u from (%.1f, %.1f): %zu echoes (Bob: %zu real, %zu clone)\n", r.tick,
                        r.origin.x, r.origin.z, r.echoes.size(), bobReal, bobFake);
            check(r.tick == scanTick, "the scan happens on the tick it was asked for");
            check(bobReal >= 1, "Bob's route is revealed (through walls, within 15 m)");
            check(bobFake >= 1, "...and so is his clone's, with the clone tell");
            check(!tooNew, "nothing newer than 0.75 s is revealed");
            check(!tooFar, "nothing outside the 15 m radius is revealed");
            bool aliceSeen = false;
            for (const Echo& e : r.echoes) aliceSeen = aliceSeen || e.owner == alice.client.localId();
            check(!aliceSeen, "a player 34 m away is not revealed");
        }
        hostButtons = kButtonScan;
        run(1, [&](int) { bobStep(false); alice.step(false, false); });
        check(scans.size() == 1, "a second scan right away is refused (cooldown)");
        check(host.snapshotFor(HostServer::kLocalId).self.abilities.scan > combat.scanCooldown - 1.0f,
              "scan cooldown is running on the host");

        // The clone keeps running the recorded route; Bob himself stands still.
        run(150, [&](int) { bobStep(false); alice.step(false, false); });
        check(!host.clonePosition(bobId, cloneAt), "the clone ends after its replay");
        run(150, [&](int) { bobStep(false); alice.step(false, false); });
        check(lengthXZ(host.snapshotFor(bobId).self.pos - bobAt) < 0.01f, "Bob did not move while his clone did");
        size_t cloneEchoes = 0, realAfter = 0, scanPulses = 0;
        float farthest = 0;
        for (const Echo& e : aliceEchoes) {
            if (e.owner == bobId && e.detail == 1 && e.type == EchoType::Move) {
                ++cloneEchoes;
                farthest = std::max(farthest, lengthXZ(e.pos - bobAt));
            }
            if (e.owner == bobId && e.detail == 0 && e.type == EchoType::Move && e.tick > scanTick) ++realAfter;
            if (e.owner == HostServer::kLocalId && e.type == EchoType::Ability) ++scanPulses;
        }
        std::printf("  Bob ran %.1f m; his clone's echoes reached %.1f m from him (%zu clone echoes)\n", bobRan, farthest,
                    cloneEchoes);
        check(cloneEchoes >= 2, "the clone leaves movement echoes that everyone receives");
        check(farthest > bobRan * 0.6f && farthest < bobRan + 1.0f, "the clone replays about the same distance");
        check(realAfter == 0, "while still, Bob leaves no genuine movement echoes");
        check(scanPulses == 1, "using Pulse Scan leaves a pulse echo for others");
        check(bob.predictor.state().abilities.clone == host.snapshotFor(bobId).self.abilities.clone ||
                  std::fabs(bob.predictor.state().abilities.clone - host.snapshotFor(bobId).self.abilities.clone) < 0.1f,
              "Bob's client predicts his clone cooldown");
        (void)hostStart;
        host.returnToLobby();
        pumpUntil(&host, {&alice.client, &bob.client}, 1.0, [&] { return false; });
    }

    std::printf("Snare Grenade\n");
    {
        host.returnToLobby();
        CombatParams gc = combat;
        gc.grenadeRespawn = 2.0f;
        alice.client.setReady(true);
        bob.client.setReady(true);
        pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return host.allClientsReady(); });
        check(host.startMatch("test_arena.map", widen(root + "/assets/maps/test_arena.map"), params, echoSettings, gc,
                              false, error),
              "grenade match starts");
        MatchStart a4, b4;
        bool got = pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
            static bool a = false, b = false;
            a = a || alice.client.takeMatchStart(a4);
            b = b || bob.client.takeMatchStart(b4);
            return a && b;
        });
        check(got && alice.beginMatch(a4) && bob.beginMatch(b4), "clients begin the grenade match");
        check(a4.combat.grenadeRadius == gc.grenadeRadius && a4.combat.grenadeRespawn == gc.grenadeRespawn &&
                  a4.params.slowedSpeed == params.slowedSpeed,
              "match start carries the grenade settings");
        check(host.snapshotFor(HostServer::kLocalId).pickups == 0x1Fu, "all 5 pick-ups are there at the start");

        uint32_t hostSeq = 2500000;  // host input numbers only grow: between the Abilities and Match flow sections
        float hostYaw = 0, hostPitch = 0;
        bool hostWalk = false;
        uint8_t hostButtons = 0;
        auto run = [&](int ticks, const std::function<bool()>& until) {
            for (int t = 0; t < ticks; ++t) {
                InputCmd hc;
                hc.seq = hostSeq++;
                hc.yaw = hostYaw;
                hc.pitch = hostPitch;
                hc.forward = hostWalk ? 1 : 0;
                hc.buttons = hostButtons;
                hostButtons = 0;
                host.submitLocalInput(hc);
                host.service();
                host.tick(kDt);
                alice.client.service();
                bob.client.service();
                alice.step(false, false);
                bob.step(false, false);
                alice.receive();
                bob.receive();
                alice.client.takeEchoes();
                bob.client.takeEchoes();
                host.takeLocalEchoes();
                Sleep(1);
                if (until && until()) return true;
            }
            return false;
        };
        auto hostSelf = [&] { return host.snapshotFor(HostServer::kLocalId).self; };

        // The host walks over the pick-up at (0, 0, -12) (index 4).
        const Vec3 start = host.matchStartFor(HostServer::kLocalId).spawnPos;
        hostYaw = std::atan2(0.0f - start.x, -12.0f - start.z);
        hostWalk = true;
        check(run(400, [&] { return hostSelf().grenades == 1; }), "walking over a pick-up gives a grenade");
        hostWalk = false;
        run(6, nullptr);
        check((bob.last.pickups & (1u << 4)) == 0 && (bob.last.pickups & 0xFu) == 0xFu,
              "the taken pick-up is gone for everyone, the others stay");

        // Throw it at the host's own feet.
        run(30, nullptr);  // stop
        hostPitch = -1.45f;
        hostButtons = kButtonGrenade;
        run(1, nullptr);
        check(hostSelf().grenades == 0, "throwing uses the grenade");
        check(run(120, [&] { return !host.snares().empty(); }), "the grenade bursts into a Snare zone");
        const Vec3 hostAt = hostSelf().pos;
        if (!host.snares().empty())
            check(lengthXZ(host.snares()[0].center - hostAt) < 2.5f, "...at the host's feet");
        run(4, nullptr);
        auto hasHost = [](const Snapshot& s) {
            for (const PlayerSnapshot& p : s.revealed)
                if (p.id == HostServer::kLocalId) return true;
            return false;
        };
        check(bob.last.snares.size() == 1 && hasHost(bob.last) && hasHost(alice.last),
              "clients see the zone, and the host in it, live");
        if (!bob.last.revealed.empty())
            check(lengthXZ(bob.last.revealed[0].pos - hostAt) < 0.5f, "...at the host's real position");

        // Walking inside the zone: slowed.
        hostWalk = true;
        run(45, nullptr);
        const PlayerState inside = hostSelf();
        check(inside.slowed && lengthXZ(inside.vel) < params.walkSpeed * params.slowedSpeed + 0.1f &&
                  lengthXZ(inside.vel) > 1.0f,
              "inside the zone the host is slowed");
        std::printf("  speed inside the zone %.2f m/s (walk %.1f x %.2f)\n", lengthXZ(inside.vel), params.walkSpeed,
                    params.slowedSpeed);
        hostWalk = false;

        // The pick-up comes back after grenadeRespawn (2 s here); the zone ends after grenadeDuration.
        check(run(200, [&] { return (bob.last.pickups & (1u << 4)) != 0; }), "the pick-up comes back");
        check(run(static_cast<int>(gc.grenadeDuration * 60) + 60, [&] { return host.snares().empty(); }),
              "the zone ends after its duration");
        run(6, nullptr);
        check(bob.last.snares.empty() && bob.last.revealed.empty() && !hostSelf().slowed,
              "...and nobody is revealed or slowed any more");
        host.returnToLobby();
    }

    std::printf("Match flow: countdown, time limit, sudden death, results, rematch\n");
    {
        MatchRules rules;
        rules.countdown = 1.0f;
        rules.duration = 2.0f;
        rules.suddenDeath = 5.0f;
        host.setMatchRules(rules);
        std::vector<MatchResult> aliceResults, bobResults;
        MatchResult hostResult;
        bool hostGot = false;
        uint32_t hostSeq = 3000000;
        bool hostFire = false;
        float hostYaw = 0, hostPitch = 0;
        auto run = [&](int ticks, const std::function<void(int)>& each) {
            for (int t = 0; t < ticks; ++t) {
                if (each) each(t);
                InputCmd hc;
                hc.seq = hostSeq++;
                hc.yaw = hostYaw;
                hc.pitch = hostPitch;
                hc.buttons = hostFire ? kButtonFire : 0;
                host.submitLocalInput(hc);
                host.service();
                host.tick(kDt);
                alice.client.service();
                bob.client.service();
                alice.receive();
                bob.receive();
                MatchResult m;
                if (alice.client.takeMatchResult(m)) aliceResults.push_back(m);
                if (bob.client.takeMatchResult(m)) bobResults.push_back(m);
                if (host.takeLocalResult(hostResult)) hostGot = true;
                alice.client.takeEchoes();
                bob.client.takeEchoes();
                alice.client.takeKills();
                bob.client.takeKills();
                alice.client.takeDamage();
                bob.client.takeDamage();
                alice.client.takeHitConfirms();
                host.takeLocalEchoes();
                host.takeLocalDamage();
                host.takeLocalHitConfirms();
                host.takeKills();
                Sleep(1);
            }
        };
        auto startAndJoin = [&](const char* what) {
            alice.client.setReady(true);
            bob.client.setReady(true);
            pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] { return host.allClientsReady(); });
            const bool ok = host.startMatch("test_arena.map", widen(root + "/assets/maps/test_arena.map"), params,
                                            echoSettings, combat, false, error);
            MatchStart am, bm;
            bool a = false, b = false;
            pumpUntil(&host, {&alice.client, &bob.client}, 2.0, [&] {
                a = a || alice.client.takeMatchStart(am);
                b = b || bob.client.takeMatchStart(bm);
                return a && b;
            });
            check(ok && a && b && alice.beginMatch(am) && bob.beginMatch(bm), what);
            return am;
        };

        // 1) A tie at the time limit goes to sudden death; the next point wins.
        const MatchStart m1 = startAndJoin("timed match starts");
        check(m1.rules.duration == 2.0f && m1.rules.countdown == 1.0f, "clients receive the match rules");
        check(host.matchPhase() == MatchPhase::Countdown, "the match opens with a countdown");
        const Vec3 aliceStart = host.snapshotFor(alice.client.localId()).self.pos;
        run(30, [&](int) { alice.step(true, false); bob.step(false, false); });
        check(lengthXZ(host.snapshotFor(alice.client.localId()).self.pos - aliceStart) < 0.01f,
              "nobody can move during the countdown");
        run(40, [&](int) { alice.step(false, false); bob.step(false, false); });
        check(host.matchPhase() == MatchPhase::Playing, "...then the match starts");
        const uint32_t end = host.phaseEndTick();
        check(end > host.serverTick() && end - host.serverTick() <= 120, "a 2 s clock is running");
        run(130, [&](int) { alice.step(false, false); bob.step(false, false); });
        check(host.matchPhase() == MatchPhase::SuddenDeath, "0-0 at the time limit: sudden death");
        check(!hostGot && aliceResults.empty(), "no result yet");
        // The host scores: Bob walks off the map? Simpler: the host shoots Bob dead with the rail (3 shots).
        const Vec3 bobPos = host.snapshotFor(bob.client.localId()).self.pos;
        const Vec3 hostPos = host.snapshotFor(HostServer::kLocalId).self.pos;
        const Vec3 d = bobPos + Vec3{0, 1.1f, 0} - (hostPos + Vec3{0, params.eyeHeight, 0});
        hostYaw = std::atan2(d.x, d.z);
        hostPitch = std::atan2(d.y, lengthXZ(d));
        bob.pitch = 1.2f;
        run(1, [&](int) { bob.step(false, false, true); });  // Bob fires into the sky: his protection ends
        hostFire = true;  // hold the trigger until someone scores
        for (int t = 0; t < 280 && !hostGot; ++t) run(1, [&](int) { alice.step(false, false); bob.step(false, false); });
        hostFire = false;
        run(20, [&](int) { alice.step(false, false); bob.step(false, false); });
        std::printf("  sudden death: host result %d, winner %d, alice got %zu, bob got %zu\n", hostGot ? 1 : 0,
                    hostResult.winner, aliceResults.size(), bobResults.size());
        check(hostGot && hostResult.winner == HostServer::kLocalId && hostResult.suddenDeath,
              "the first score in sudden death wins");
        check(aliceResults.size() == 1 && bobResults.size() == 1 && aliceResults[0].winner == HostServer::kLocalId,
              "every client gets the result");
        if (!aliceResults.empty())
            check(aliceResults[0].scores.size() == 3 && aliceResults[0].scores[0].id == HostServer::kLocalId &&
                      aliceResults[0].names[0] == "Hosty",
                  "results list the winner first, with names");
        check(host.matchPhase() == MatchPhase::Over, "the match is over");
        const Vec3 alicePos = host.snapshotFor(alice.client.localId()).self.pos;
        run(30, [&](int) { alice.step(true, false); bob.step(false, false); });
        check(lengthXZ(host.snapshotFor(alice.client.localId()).self.pos - alicePos) < 0.01f,
              "nobody can move after the end");

        // 2) Rematch straight from the results: nobody scores, the sudden death runs out: a draw.
        aliceResults.clear();
        bobResults.clear();
        hostGot = false;
        startAndJoin("rematch starts from the results screen");
        check(host.matchPhase() == MatchPhase::Countdown, "the rematch has its own countdown");
        run(60 + 120 + 300 + 20, [&](int) { alice.step(false, false); bob.step(false, false); });
        check(hostGot && hostResult.winner == 255 && !aliceResults.empty() && aliceResults[0].winner == 255,
              "still tied after sudden death: a draw");
        for (const ScoreLine& l : hostResult.scores) check(l.score == 0 && l.kills == 0, "the rematch starts from zero");
        host.setMatchRules({});
        host.returnToLobby();
        pumpUntil(&host, {&alice.client, &bob.client}, 1.0, [&] { return false; });
    }

    std::printf("Host ends the session\n");
    host.stop();
    bool aliceLeft = pumpUntil(nullptr, {&alice.client, &bob.client}, 3.0, [&] {
        return alice.client.state() == GameClient::State::Disconnected &&
               bob.client.state() == GameClient::State::Disconnected;
    });
    check(aliceLeft && alice.client.reason() == DisconnectReason::HostLeft, "clients told the host left");

    std::printf("Joining an address with no host\n");
    {
        GameClient lonely;
        lonely.connect("127.0.0.1", kPort + 5, "Nobody", error);
        pumpUntil(nullptr, {&lonely}, 9.0, [&] { return lonely.state() == GameClient::State::Disconnected; });
        check(lonely.reason() == DisconnectReason::ConnectFailed, "times out with a clear 'could not reach host'");
    }

    std::printf("Bots\n");
    {
        // A LAN lobby full of bots still lets a friend in: they take a bot's place.
        HostServer lan;
        HostSettings ls = hs;
        ls.port = kPort + 10;
        ls.discoveryPort = kDiscoveryPort + 10;
        ls.maxPlayers = 3;
        check(lan.start(ls, error), "LAN host for the bot tests");
        const BotParams normal = BotParams::fromConfig(config, BotSkill::Normal);
        lan.setBots(5, BotSkill::Normal, normal, 6);
        check(lan.botCount() == 2 && lan.lobby().players.size() == 3, "bots are capped by the free slots");
        int botsInLobby = 0;
        for (const LobbyPlayer& p : lan.lobby().players) botsInLobby += p.isBot && p.ready && !p.isHost ? 1 : 0;
        check(botsInLobby == 2 && lan.allClientsReady(), "bots show in the lobby as ready bots");
        bool distinct = true;
        for (const LobbyPlayer& p : lan.lobby().players) distinct = distinct && p.loadout[0] != p.loadout[1];
        check(distinct, "bots carry two different weapons");
        GameClient carol;
        check(carol.connect("127.0.0.1", ls.port, "Carol", error), "Carol connect call");
        const bool in = pumpUntil(&lan, {&carol}, 3.0, [&] { return carol.state() == GameClient::State::Lobby; });
        check(in && lan.botCount() == 1 && lan.lobby().players.size() == 3, "a joining player takes a bot's place");
        carol.disconnect();
        pumpUntil(&lan, {&carol}, 0.5, [&] { return false; });
        lan.stop();

        // Practice: nobody can find the session, and bots play a real match.
        HostServer practice;
        HostSettings ps = hs;
        ps.port = kPort;  // ignored: practice takes any free port
        ps.practice = true;
        ps.maxPlayers = kMaxPlayers;
        check(practice.start(ps, error), "practice session starts");
        check(practice.practice() && !practice.discoveryActive(), "practice is hidden from the LAN");
        practice.setBots(4, BotSkill::Hard, BotParams::fromConfig(config, BotSkill::Hard), 6);
        check(practice.botCount() == 4 && practice.allClientsReady(), "four bots, ready to play");
        practice.setMatchRules({});
        check(practice.startMatch("ruins_courtyard.map", widen(root + "/assets/maps/ruins_courtyard.map"), params,
                                  echoSettings, combat, false, error),
              "practice match starts on Ruins Courtyard");
        std::vector<uint8_t> botIds;
        for (const LobbyPlayer& p : practice.lobby().players)
            if (p.isBot) botIds.push_back(p.id);
        std::vector<Vec3> last(botIds.size());
        std::vector<float> walked(botIds.size(), 0.0f);
        for (size_t i = 0; i < botIds.size(); ++i) last[i] = practice.snapshotFor(botIds[i]).self.pos;
        int weaponKills = 0, falls = 0;
        auto runPractice = [&](HostServer& h, int seconds) {
            for (int t = 0; t < seconds * kTickRate; ++t) {
                h.tick(1.0f / kTickRate);
                if (t % 30 == 0) {
                    h.service();
                    for (size_t i = 0; i < botIds.size(); ++i) {
                        const Snapshot s = h.snapshotFor(botIds[i]);
                        if (s.self.alive) walked[i] += lengthXZ(s.self.pos - last[i]);
                        last[i] = s.self.pos;
                    }
                }
                for (const KillInfo& k : h.takeKills()) (k.killer == k.victim ? falls : weaponKills)++;
                h.takeLocalEchoes();
                h.takeLocalDamage();
                h.takeLocalHitConfirms();
            }
        };
        runPractice(practice, 150);
        float least = 1e9f;
        for (float w : walked) least = std::min(least, w);
        std::printf("  bots: least walked %.0f m, %u shots, %d kills, %d falls\n", least, practice.botShots(), weaponKills,
                    falls);
        check(least > 40.0f, "every bot walks around the map");
        check(practice.botShots() > 20, "bots shoot at what the echoes show");
        check(weaponKills >= 1, "bots score eliminations");

        // Rooftops: bots must not walk off the edge.
        practice.returnToLobby();
        check(practice.startMatch("neon_rooftops.map", widen(root + "/assets/maps/neon_rooftops.map"), params,
                                  echoSettings, combat, false, error),
              "practice match starts on Neon Rooftops");
        for (size_t i = 0; i < botIds.size(); ++i) last[i] = practice.snapshotFor(botIds[i]).self.pos;
        falls = 0;
        std::fill(walked.begin(), walked.end(), 0.0f);
        runPractice(practice, 90);
        least = 1e9f;
        for (float w : walked) least = std::min(least, w);
        std::printf("  rooftops: %d falls, least walked %.0f m\n", falls, least);
        check(falls <= 1, "bots rarely fall off the rooftops");
        check(least > 30.0f, "...and still get around up there");

        std::printf("Training target\n");
        practice.returnToLobby();
        BotParams train;
        train.training = true;
        practice.setBots(1, BotSkill::Easy, train, 6);
        const uint8_t dummy = practice.lobby().players.back().id;
        for (const char* map : {"ruins_courtyard.map"}) {  // where training always takes place
            check(practice.startMatch(map, widen(root + "/assets/maps/" + map), params, echoSettings, combat, false, error), map);
            const uint32_t shotsBefore = practice.botShots();
            const Vec3 me = practice.snapshotFor(HostServer::kLocalId).self.pos;
            const float yaw = practice.matchStartFor(HostServer::kLocalId).spawnYaw;
            float nearest = 1e9f, farthest = 0, widest = 0, path = 0;
            Vec3 prev = practice.snapshotFor(dummy).self.pos;
            size_t echoes = 0;
            for (int t = 0; t < 20 * kTickRate; ++t) {
                practice.tick(1.0f / kTickRate);
                const Vec3 p = practice.snapshotFor(dummy).self.pos, d = p - me;
                path += lengthXZ(p - prev);
                prev = p;
                nearest = std::min(nearest, lengthXZ(d));
                farthest = std::max(farthest, lengthXZ(d));
                widest = std::max(widest, std::fabs(std::remainder(std::atan2(d.x, d.z) - yaw, 6.2831853f)));
                echoes += practice.takeLocalEchoes().size();
            }
            std::printf("  target: %.1f to %.1f m away, %.0f degrees to the side at most, %.1f m/s, %zu echoes\n", nearest, farthest,
                        widest * 57.3f, path / 20.0f, echoes);
            check(nearest > 4.0f && farthest < 17.0f && widest < 0.79f, "the training target stays in front of the player");
            check(path > 25.0f && path < 60.0f && echoes >= 5, "it walks slowly and leaves echoes");
            check(practice.botShots() == shotsBefore, "it never shoots");
            practice.returnToLobby();
        }
        practice.setBots(4, BotSkill::Hard, BotParams::fromConfig(config, BotSkill::Hard), 6);

        std::printf("Rounds\n");
        practice.returnToLobby();
        MatchRules rr;
        rr.countdown = 1;
        rr.duration = 25;
        rr.suddenDeath = 10;
        rr.rounds = 3;
        rr.roundBreak = 2;
        practice.setMatchRules(rr);
        check(practice.startMatch("ruins_courtyard.map", widen(root + "/assets/maps/ruins_courtyard.map"), params,
                                  echoSettings, combat, false, error),
              "best-of-3 match starts");
        check(practice.round() == 1 && practice.matchStartFor(HostServer::kLocalId).rules.rounds == 3,
              "round 1 of 3, and clients are told how many rounds");
        bool sawRoundOver = false, scoresReset = false, roundInSnapshot = false;
        uint8_t lastRound = 1;
        MatchResult rounds;
        bool gotRounds = false;
        for (int t = 0; t < (3 * (1 + 25 + 10 + 2) + 5) * kTickRate && !gotRounds; ++t) {
            practice.tick(1.0f / kTickRate);
            if (practice.matchPhase() == MatchPhase::RoundOver) sawRoundOver = true;
            if (practice.round() != lastRound) {
                lastRound = practice.round();
                bool allZero = true;
                for (const ScoreLine& l : practice.scores()) allZero = allZero && l.score == 0;
                scoresReset = scoresReset || allZero;
                const Snapshot s = practice.snapshotFor(HostServer::kLocalId);
                roundInSnapshot = s.round == lastRound && s.self.alive;
            }
            practice.takeKills();
            practice.takeLocalEchoes();
            practice.takeLocalDamage();
            practice.takeLocalHitConfirms();
            gotRounds = practice.takeLocalResult(rounds);
        }
        int totalWins = 0, best = 0;
        for (const ScoreLine& l : rounds.scores) {
            totalWins += l.roundWins;
            best = std::max<int>(best, l.roundWins);
        }
        std::printf("  rounds: played %u, winner %d with %d round wins\n", lastRound, rounds.winner == 255 ? -1 : rounds.winner,
                    best);
        check(gotRounds && rounds.rounds == 3, "the match ends after its rounds");
        check(sawRoundOver && lastRound >= 2, "a break between rounds, then the next round");
        check(scoresReset && roundInSnapshot, "each round starts from zero points, everyone alive, round in snapshots");
        check(totalWins <= static_cast<int>(lastRound), "at most one winner per round");
        check(rounds.winner == 255 || (!rounds.scores.empty() && rounds.scores[0].id == rounds.winner),
              "results list the winner first");
        check(lastRound == 3 || best >= 2, "a match ends early only once someone has 2 of 3 rounds");
        {
            ByteWriter w;
            write(w, rounds);
            ByteReader r(w.data().data(), w.data().size());
            MatchResult back;
            check(read(r, back) && back.rounds == 3 && back.scores.size() == rounds.scores.size() &&
                      back.scores[0].roundWins == rounds.scores[0].roundWins,
                  "round wins survive the network format");
        }
        practice.setMatchRules({});
        practice.stop();
    }

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
