#include "net/Protocol.h"

#include <algorithm>
#include <cstring>

namespace at::net {

uint32_t fnv1a(const void* data, size_t len, uint32_t seed) {
    uint32_t h = seed;
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

uint32_t buildHash() {
    static const uint32_t h = fnv1a(AT_VERSION_STRING, std::strlen(AT_VERSION_STRING));
    return h;
}

const char* describe(DisconnectReason reason) {
    switch (reason) {
    case DisconnectReason::None: return "Disconnected.";
    case DisconnectReason::VersionMismatch:
        return "The host is running a different game build. Everyone must use the same version (shown on the main menu).";
    case DisconnectReason::LobbyFull: return "The lobby is full.";
    case DisconnectReason::MatchInProgress: return "A match is in progress. Try again when the host returns to the lobby.";
    case DisconnectReason::HostLeft: return "The host ended the session.";
    case DisconnectReason::Timeout: return "Lost connection to the host (timed out).";
    case DisconnectReason::BadMessage: return "Connection closed: invalid data received.";
    case DisconnectReason::MapMismatch:
        return "Your map files differ from the host's. Make sure everyone uses the same game package.";
    case DisconnectReason::ConnectFailed:
        return "Could not reach the host. Check the IP address, that the host is in the lobby, that you are on the same "
               "network, and that Windows Firewall allows AFTERTRACE on private networks.";
    }
    return "Disconnected.";
}

void write(ByteWriter& w, const Vec3& v) {
    w.f32(v.x);
    w.f32(v.y);
    w.f32(v.z);
}
bool read(ByteReader& r, Vec3& v) { return r.f32(v.x) && r.f32(v.y) && r.f32(v.z); }

void write(ByteWriter& w, const PlayerState& s) {
    write(w, s.pos);
    write(w, s.vel);
    w.boolean(s.grounded);
    w.boolean(s.alive);
    const WeaponState& ws = s.weapons;
    w.u8(ws.loadout[0]);
    w.u8(ws.loadout[1]);
    w.u8(ws.slot);
    w.u8(ws.ammo[0]);
    w.u8(ws.ammo[1]);
    w.f32(ws.reload[0]);
    w.f32(ws.reload[1]);
    w.f32(ws.cooldown);
    w.f32(ws.swap);
    w.u16(ws.shots);
    w.f32(s.abilities.scan);
    w.f32(s.abilities.clone);
    w.u8(s.grenades);
    w.boolean(s.slowed);
}
bool read(ByteReader& r, PlayerState& s) {
    WeaponState& ws = s.weapons;
    if (!(read(r, s.pos) && read(r, s.vel) && r.boolean(s.grounded) && r.boolean(s.alive) && r.u8(ws.loadout[0]) &&
          r.u8(ws.loadout[1]) && r.u8(ws.slot) && r.u8(ws.ammo[0]) && r.u8(ws.ammo[1]) && r.f32(ws.reload[0]) &&
          r.f32(ws.reload[1]) && r.f32(ws.cooldown) && r.f32(ws.swap) && r.u16(ws.shots) &&
          r.f32(s.abilities.scan) && r.f32(s.abilities.clone) && r.u8(s.grenades) && r.boolean(s.slowed)))
        return false;
    for (uint8_t& l : ws.loadout) l = static_cast<uint8_t>(l % at::kWeaponCount);
    ws.slot = ws.slot & 1;
    return true;
}

void write(ByteWriter& w, const MoveParams& p) {
    for (float v : {p.radius, p.height, p.eyeHeight, p.walkSpeed, p.groundAccel, p.airAccel, p.friction,
                    p.stopSpeed, p.gravity, p.jumpVelocity, p.stepHeight, p.maxFallSpeed, p.slowedSpeed})
        w.f32(v);
}
bool read(ByteReader& r, MoveParams& p) {
    return r.f32(p.radius) && r.f32(p.height) && r.f32(p.eyeHeight) && r.f32(p.walkSpeed) &&
           r.f32(p.groundAccel) && r.f32(p.airAccel) && r.f32(p.friction) && r.f32(p.stopSpeed) &&
           r.f32(p.gravity) && r.f32(p.jumpVelocity) && r.f32(p.stepHeight) && r.f32(p.maxFallSpeed) &&
           r.f32(p.slowedSpeed);
}

void write(ByteWriter& w, const InputCmd& c) {
    w.u32(c.seq);
    w.i8(c.forward);
    w.i8(c.right);
    w.f32(c.yaw);
    w.f32(c.pitch);
    w.u8(c.buttons);
}
bool read(ByteReader& r, InputCmd& c) {
    if (!(r.u32(c.seq) && r.i8(c.forward) && r.i8(c.right) && r.f32(c.yaw) && r.f32(c.pitch) && r.u8(c.buttons)))
        return false;
    // Clamp anything a modified client could send.
    if (c.forward < -1) c.forward = -1;
    if (c.forward > 1) c.forward = 1;
    if (c.right < -1) c.right = -1;
    if (c.right > 1) c.right = 1;
    if (!std::isfinite(c.yaw)) c.yaw = 0;
    if (!std::isfinite(c.pitch)) c.pitch = 0;
    c.pitch = std::clamp(c.pitch, -1.56f, 1.56f);
    return true;
}

void write(ByteWriter& w, const LobbyInfo& l) {
    w.str(l.sessionName);
    w.str(l.mapName);
    w.u8(l.maxPlayers);
    w.u8(static_cast<uint8_t>(l.players.size()));
    for (const LobbyPlayer& p : l.players) {
        w.u8(p.id);
        w.str(p.name);
        w.boolean(p.ready);
        w.boolean(p.isHost);
        w.boolean(p.isBot);
        w.u8(p.outfit);
        w.u8(p.loadout[0]);
        w.u8(p.loadout[1]);
    }
}
bool read(ByteReader& r, LobbyInfo& l) {
    uint8_t count = 0;
    if (!(r.str(l.sessionName) && r.str(l.mapName) && r.u8(l.maxPlayers) && r.u8(count))) return false;
    if (count > kMaxPlayers) return false;
    l.players.resize(count);
    for (LobbyPlayer& p : l.players)
        if (!(r.u8(p.id) && r.str(p.name) && r.boolean(p.ready) && r.boolean(p.isHost) && r.boolean(p.isBot) && r.u8(p.outfit) &&
              r.u8(p.loadout[0]) && r.u8(p.loadout[1])))
            return false;
    return true;
}

void write(ByteWriter& w, const MatchStart& m) {
    w.u16(m.matchId);
    w.str(m.mapFile);
    w.u32(m.mapHash);
    write(w, m.params);
    write(w, m.spawnPos);
    w.f32(m.spawnYaw);
    w.boolean(m.debugShowPlayers);
    write(w, m.echo);
    write(w, m.combat);
    w.u8(m.loadout[0]);
    w.u8(m.loadout[1]);
    w.f32(m.rules.countdown);
    w.f32(m.rules.duration);
    w.f32(m.rules.suddenDeath);
    w.u8(m.rules.rounds);
    w.f32(m.rules.roundBreak);
}
bool read(ByteReader& r, MatchStart& m) {
    return r.u16(m.matchId) && r.str(m.mapFile) && r.u32(m.mapHash) && read(r, m.params) &&
           read(r, m.spawnPos) && r.f32(m.spawnYaw) && r.boolean(m.debugShowPlayers) && read(r, m.echo) &&
           read(r, m.combat) && r.u8(m.loadout[0]) && r.u8(m.loadout[1]) && m.loadout[0] < at::kWeaponCount &&
           m.loadout[1] < at::kWeaponCount && r.f32(m.rules.countdown) && r.f32(m.rules.duration) &&
           r.f32(m.rules.suddenDeath) && r.u8(m.rules.rounds) && r.f32(m.rules.roundBreak) && m.rules.rounds >= 1;
}

void write(ByteWriter& w, const at::Echo& e) {
    w.u32(e.id);
    w.u8(e.owner);
    w.u8(static_cast<uint8_t>(e.type));
    w.u32(e.tick);
    w.u32(e.dueTick);
    write(w, e.pos);
    w.f32(e.yaw);
    size_t n = std::min(e.path.size(), at::kMaxEchoPath);
    w.u8(static_cast<uint8_t>(n));
    for (size_t i = 0; i < n; ++i) write(w, e.path[i]);
    w.u8(e.detail);
    w.f32(e.pitch);
}
bool read(ByteReader& r, at::Echo& e) {
    uint8_t type = 0, n = 0;
    if (!(r.u32(e.id) && r.u8(e.owner) && r.u8(type) && r.u32(e.tick) && r.u32(e.dueTick) && read(r, e.pos) &&
          r.f32(e.yaw) && r.u8(n)))
        return false;
    if (n > at::kMaxEchoPath || type < 1 || type > 7) return false;
    e.type = static_cast<at::EchoType>(type);
    e.path.resize(n);
    for (Vec3& p : e.path)
        if (!read(r, p)) return false;
    return r.u8(e.detail) && r.f32(e.pitch);
}

void write(ByteWriter& w, const at::CombatParams& c) {
    for (const at::WeaponDef& d : c.weapons) {
        for (float v : {d.damage, d.interval, d.reload, d.spreadDeg, d.range, d.falloffStart, d.falloffEnd,
                        d.falloffMin, d.headshot})
            w.f32(v);
        w.u8(static_cast<uint8_t>(d.magazine));
        w.u8(static_cast<uint8_t>(d.pellets));
    }
    for (float v : {c.health, c.respawnDelay, c.spawnProtectionMax, c.assistWindow, c.swapTime, c.directionJitterDeg})
        w.f32(v);
    w.u8(static_cast<uint8_t>(c.scoreElimination));
    w.u8(static_cast<uint8_t>(c.scoreAssist));
    for (float v : {c.scanCooldown, c.scanRadius, c.scanMinAge, c.scanMaxAge, c.scanDuration, c.cloneCooldown,
                    c.cloneSeconds, c.grenadeRadius, c.grenadeDuration, c.grenadeThrowSpeed, c.grenadeFuse,
                    c.grenadeRespawn})
        w.f32(v);
    w.u8(static_cast<uint8_t>(c.grenadeMax));
}
bool read(ByteReader& r, at::CombatParams& c) {
    for (at::WeaponDef& d : c.weapons) {
        uint8_t mag = 0, pellets = 0;
        if (!(r.f32(d.damage) && r.f32(d.interval) && r.f32(d.reload) && r.f32(d.spreadDeg) && r.f32(d.range) &&
              r.f32(d.falloffStart) && r.f32(d.falloffEnd) && r.f32(d.falloffMin) && r.f32(d.headshot) && r.u8(mag) &&
              r.u8(pellets)))
            return false;
        d.magazine = std::max<int>(1, mag);
        d.pellets = std::clamp<int>(pellets, 1, 12);
    }
    uint8_t se = 0, sa = 0;
    if (!(r.f32(c.health) && r.f32(c.respawnDelay) && r.f32(c.spawnProtectionMax) && r.f32(c.assistWindow) &&
          r.f32(c.swapTime) && r.f32(c.directionJitterDeg) && r.u8(se) && r.u8(sa)))
        return false;
    c.scoreElimination = se;
    c.scoreAssist = sa;
    uint8_t gmax = 0;
    if (!(r.f32(c.scanCooldown) && r.f32(c.scanRadius) && r.f32(c.scanMinAge) && r.f32(c.scanMaxAge) &&
          r.f32(c.scanDuration) && r.f32(c.cloneCooldown) && r.f32(c.cloneSeconds) && r.f32(c.grenadeRadius) &&
          r.f32(c.grenadeDuration) && r.f32(c.grenadeThrowSpeed) && r.f32(c.grenadeFuse) &&
          r.f32(c.grenadeRespawn) && r.u8(gmax)))
        return false;
    c.grenadeMax = std::max<int>(1, gmax);
    return true;
}

void write(ByteWriter& w, const DamageInfo& d) {
    w.u8(d.amount);
    w.u8(d.health);
    w.f32(d.fromYaw);
    w.u8(d.attacker);
    w.boolean(d.fatal);
}
bool read(ByteReader& r, DamageInfo& d) {
    return r.u8(d.amount) && r.u8(d.health) && r.f32(d.fromYaw) && r.u8(d.attacker) && r.boolean(d.fatal) &&
           std::isfinite(d.fromYaw);
}

void write(ByteWriter& w, const KillInfo& k) {
    w.u8(k.killer);
    w.u8(k.victim);
    w.u8(k.weapon);
    w.u8(static_cast<uint8_t>(std::min<size_t>(k.assists.size(), kMaxPlayers)));
    for (size_t i = 0; i < k.assists.size() && i < static_cast<size_t>(kMaxPlayers); ++i) w.u8(k.assists[i]);
    write(w, k.pos);
    w.f32(k.yaw);
}
bool read(ByteReader& r, KillInfo& k) {
    uint8_t n = 0;
    if (!(r.u8(k.killer) && r.u8(k.victim) && r.u8(k.weapon) && r.u8(n)) || n > kMaxPlayers) return false;
    k.assists.resize(n);
    for (uint8_t& a : k.assists)
        if (!r.u8(a)) return false;
    return read(r, k.pos) && r.f32(k.yaw) && std::isfinite(k.pos.x) && std::isfinite(k.pos.y) &&
           std::isfinite(k.pos.z) && std::isfinite(k.yaw);
}

void write(ByteWriter& w, const ScanResult& s) {
    w.u32(s.tick);
    write(w, s.origin);
    const size_t n = std::min<size_t>(s.echoes.size(), 64);
    w.u8(static_cast<uint8_t>(n));
    for (size_t i = 0; i < n; ++i) write(w, s.echoes[i]);
}
bool read(ByteReader& r, ScanResult& s) {
    uint8_t n = 0;
    if (!(r.u32(s.tick) && read(r, s.origin) && r.u8(n)) || n > 64) return false;
    s.echoes.resize(n);
    for (at::Echo& e : s.echoes)
        if (!read(r, e)) return false;
    return true;
}

void write(ByteWriter& w, const std::vector<ScoreLine>& s) {
    w.u8(static_cast<uint8_t>(std::min<size_t>(s.size(), kMaxPlayers)));
    for (size_t i = 0; i < s.size() && i < static_cast<size_t>(kMaxPlayers); ++i) {
        w.u8(s[i].id);
        w.u16(s[i].kills);
        w.u16(s[i].deaths);
        w.u16(s[i].assists);
        w.u16(static_cast<uint16_t>(s[i].score));
        w.u8(s[i].roundWins);
    }
}
bool read(ByteReader& r, std::vector<ScoreLine>& s) {
    uint8_t n = 0;
    if (!r.u8(n) || n > kMaxPlayers) return false;
    s.resize(n);
    for (ScoreLine& l : s) {
        uint16_t score = 0;
        if (!(r.u8(l.id) && r.u16(l.kills) && r.u16(l.deaths) && r.u16(l.assists) && r.u16(score) && r.u8(l.roundWins)))
            return false;
        l.score = static_cast<int16_t>(score);
    }
    return true;
}

void write(ByteWriter& w, const at::EchoSettings& s) {
    for (float v : {s.delay, s.lifetime, s.trailDuration, s.historyWindow, s.ownOpacity, s.moveDistance,
                    s.minInterval, s.idleInterval})
        w.f32(v);
    w.u8(static_cast<uint8_t>(std::clamp(s.maxActive, 1, 16)));
}
bool read(ByteReader& r, at::EchoSettings& s) {
    uint8_t maxActive = 0;
    if (!(r.f32(s.delay) && r.f32(s.lifetime) && r.f32(s.trailDuration) && r.f32(s.historyWindow) &&
          r.f32(s.ownOpacity) && r.f32(s.moveDistance) && r.f32(s.minInterval) && r.f32(s.idleInterval) &&
          r.u8(maxActive)))
        return false;
    s.maxActive = maxActive;
    return true;
}

void write(ByteWriter& w, const Snapshot& s) {
    w.u16(s.matchId);
    w.u32(s.serverTick);
    w.u32(s.ackSeq);
    write(w, s.self);
    w.u8(s.health);
    w.boolean(s.spawnProtected);
    w.u16(s.respawnTicks);
    w.f32(s.spawnYaw);
    w.u8(static_cast<uint8_t>(s.others.size()));
    for (const PlayerSnapshot& o : s.others) {
        w.u8(o.id);
        write(w, o.pos);
    }
    w.u8(static_cast<uint8_t>(s.phase));
    w.u32(s.phaseEndTick);
    w.u8(s.round);
    w.u8(s.roundWinner);
    w.u32(s.pickups);
    w.u8(static_cast<uint8_t>(std::min<size_t>(s.grenades.size(), 255)));
    for (size_t i = 0; i < s.grenades.size() && i < 255; ++i) {
        w.u16(s.grenades[i].id);
        w.u8(s.grenades[i].owner);
        write(w, s.grenades[i].pos);
    }
    w.u8(static_cast<uint8_t>(std::min<size_t>(s.snares.size(), 255)));
    for (size_t i = 0; i < s.snares.size() && i < 255; ++i) {
        const SnareZone& z = s.snares[i];
        w.u16(z.id);
        w.u8(z.owner);
        write(w, z.center);
        w.u32(z.startTick);
        w.u32(z.endTick);
    }
    w.u8(static_cast<uint8_t>(s.revealed.size()));
    for (const PlayerSnapshot& o : s.revealed) {
        w.u8(o.id);
        write(w, o.pos);
    }
}
bool read(ByteReader& r, Snapshot& s) {
    uint8_t count = 0;
    if (!(r.u16(s.matchId) && r.u32(s.serverTick) && r.u32(s.ackSeq) && read(r, s.self) && r.u8(s.health) &&
          r.boolean(s.spawnProtected) && r.u16(s.respawnTicks) && r.f32(s.spawnYaw) && r.u8(count)))
        return false;
    if (count > kMaxPlayers) return false;
    s.others.resize(count);
    for (PlayerSnapshot& o : s.others)
        if (!(r.u8(o.id) && read(r, o.pos))) return false;
    uint8_t phase = 0;
    if (!(r.u8(phase) && r.u32(s.phaseEndTick) && r.u8(s.round) && r.u8(s.roundWinner)) || phase > 4) return false;
    s.phase = static_cast<MatchPhase>(phase);
    uint8_t n = 0;
    if (!(r.u32(s.pickups) && r.u8(n))) return false;
    s.grenades.resize(n);
    for (GrenadeShot& g : s.grenades)
        if (!(r.u16(g.id) && r.u8(g.owner) && read(r, g.pos))) return false;
    if (!r.u8(n)) return false;
    s.snares.resize(n);
    for (SnareZone& z : s.snares)
        if (!(r.u16(z.id) && r.u8(z.owner) && read(r, z.center) && r.u32(z.startTick) && r.u32(z.endTick)))
            return false;
    if (!r.u8(n) || n > kMaxPlayers) return false;
    s.revealed.resize(n);
    for (PlayerSnapshot& o : s.revealed)
        if (!(r.u8(o.id) && read(r, o.pos))) return false;
    return true;
}

void write(ByteWriter& w, const MatchResult& m) {
    w.u16(m.matchId);
    w.u8(m.winner);
    w.boolean(m.suddenDeath);
    w.u8(m.rounds);
    const size_t n = std::min<size_t>(m.scores.size(), kMaxPlayers);
    w.u8(static_cast<uint8_t>(n));
    for (size_t i = 0; i < n; ++i) {
        const ScoreLine& s = m.scores[i];
        w.u8(s.id);
        w.u16(s.kills);
        w.u16(s.deaths);
        w.u16(s.assists);
        w.u16(static_cast<uint16_t>(s.score));
        w.u8(s.roundWins);
        w.str(i < m.names.size() ? m.names[i] : std::string());
    }
}
bool read(ByteReader& r, MatchResult& m) {
    uint8_t n = 0;
    if (!(r.u16(m.matchId) && r.u8(m.winner) && r.boolean(m.suddenDeath) && r.u8(m.rounds) && r.u8(n)) || n > kMaxPlayers)
        return false;
    m.scores.resize(n);
    m.names.resize(n);
    for (size_t i = 0; i < n; ++i) {
        ScoreLine& s = m.scores[i];
        uint16_t score = 0;
        if (!(r.u8(s.id) && r.u16(s.kills) && r.u16(s.deaths) && r.u16(s.assists) && r.u16(score) && r.u8(s.roundWins) &&
              r.str(m.names[i])))
            return false;
        s.score = static_cast<int16_t>(score);
    }
    return true;
}

std::string sanitizeName(const std::string& name, const std::string& fallback) {
    std::string out;
    for (char ch : name) {
        if (ch >= 32 && ch < 127) out.push_back(ch);
        if (out.size() >= static_cast<size_t>(kMaxNameLength)) break;
    }
    size_t a = out.find_first_not_of(' ');
    size_t b = out.find_last_not_of(' ');
    out = a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
    return out.empty() ? fallback : out;
}

} // namespace at::net
