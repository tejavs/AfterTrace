#include "net/HostServer.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "net/NetSystem.h"

#include <enet/enet.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>

namespace at::net {

namespace {
constexpr float kKillPlaneY = -30.0f;
constexpr size_t kMaxCmdsPerTick = 8;
constexpr size_t kMaxPendingCmds = 16;

bool readFile(const std::wstring& path, std::string& out) {
    std::ifstream in(filePath(path), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}
}

bool HostServer::start(const HostSettings& settings, std::string& error) {
    stop();
    settings_ = settings;
    if (settings_.versionHash == 0) settings_.versionHash = buildHash();
    settings_.maxPlayers = std::clamp(settings_.maxPlayers, 1, kMaxPlayers);

    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    address.port = settings_.practice ? 0 : settings_.port;  // practice: any free port, nobody is told it
    // A couple of spare peer slots so extra joiners get a clear "lobby full" instead of silence.
    host_ = enet_host_create(&address, kMaxPlayers + 2, kChannelCount, 0, 0);
    if (!host_) {
        error = "Could not open game port " + std::to_string(settings_.port) +
                ". Is another AFTERTRACE host already running on this PC?";
        logf("Host: %s", error.c_str());
        return false;
    }
    if (!settings_.practice) responder_.start(settings_.discoveryPort);

    Player local;
    local.id = kLocalId;
    local.name = settings_.hostName;
    local.outfit = static_cast<uint8_t>(settings_.hostOutfit % kMaxOutfits);
    for (size_t i = 0; i < 2; ++i) local.loadout[i] = static_cast<uint8_t>(settings_.hostLoadout[i] % kWeaponCount);
    local.joined = true;
    local.ready = true;
    players_.push_back(local);
    phase_ = Phase::Lobby;
    rebuildLobby();
    if (settings_.practice) logf("Host: practice session started (single player with bots)");
    else logf("Host: session started on UDP %u (max %d players)", settings_.port, settings_.maxPlayers);
    return true;
}

void HostServer::stop() {
    responder_.stop();
    if (!host_) return;
    for (Player& p : players_)
        if (p.peer) enet_peer_disconnect(p.peer, static_cast<uint32_t>(DisconnectReason::HostLeft));
    // Give the disconnect notices a moment to go out.
    ENetEvent ev;
    double until = nowSeconds() + 0.3;
    while (nowSeconds() < until && enet_host_service(host_, &ev, 10) >= 0) {
        if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
    }
    enet_host_destroy(host_);
    host_ = nullptr;
    players_.clear();
    logf("Host: session stopped");
}

HostServer::Player* HostServer::find(uint8_t id) {
    for (Player& p : players_)
        if (p.id == id) return &p;
    return nullptr;
}

const HostServer::Player* HostServer::find(uint8_t id) const {
    for (const Player& p : players_)
        if (p.id == id) return &p;
    return nullptr;
}

HostServer::Player* HostServer::findByPeer(ENetPeer* peer) {
    for (Player& p : players_)
        if (p.peer == peer) return &p;
    return nullptr;
}

const MatchStart& HostServer::matchStartFor(uint8_t id) const {
    for (const Player& p : players_)
        if (p.id == id) return p.start;
    static MatchStart empty;
    return empty;
}

bool HostServer::allClientsReady() const {
    for (const Player& p : players_)
        if (p.id != kLocalId && (!p.joined || !p.ready)) return false;
    return true;
}

void HostServer::setLocalOutfit(uint8_t outfit) {
    if (Player* p = find(kLocalId)) {
        p->outfit = static_cast<uint8_t>(outfit % kMaxOutfits);
        rebuildLobby();
    }
}

void HostServer::setLocalLoadout(std::array<uint8_t, 2> loadout) {
    Player* p = find(kLocalId);
    if (!p || loadout[0] == loadout[1] || loadout[0] >= kWeaponCount || loadout[1] >= kWeaponCount) return;
    p->loadout = loadout;
    rebuildLobby();
}

void HostServer::setLobbyMapName(const std::string& name) {
    lobbyMapName_ = name;
    rebuildLobby();
}

void HostServer::rebuildLobby() {
    lobby_.sessionName = players_.empty() ? "Aftertrace" : players_.front().name + "'s game";
    if (!lobbyMapName_.empty()) lobby_.mapName = lobbyMapName_;
    else lobby_.mapName = map_.name.empty() ? "Test Arena" : map_.name;
    lobby_.maxPlayers = static_cast<uint8_t>(settings_.maxPlayers);
    lobby_.players.clear();
    for (const Player& p : players_)
        if (p.joined) lobby_.players.push_back({p.id, p.name, p.ready, p.id == kLocalId, p.bot, p.outfit, p.loadout});
    lobbyDirty_ = true;
}

void HostServer::sendTo(Player& p, const ByteWriter& w, uint8_t channel, bool reliable) {
    if (!p.peer) return;
    ENetPacket* packet = enet_packet_create(w.data().data(), w.data().size(), reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    if (enet_peer_send(p.peer, channel, packet) != 0) enet_packet_destroy(packet);
}

void HostServer::handleConnect(ENetPeer* peer, uint32_t data) {
    auto reject = [&](DisconnectReason r) {
        logf("Host: rejected connection (%s)", describe(r));
        enet_peer_disconnect_later(peer, static_cast<uint32_t>(r));
    };
    if (settings_.practice) return reject(DisconnectReason::LobbyFull);
    if (data != settings_.versionHash) return reject(DisconnectReason::VersionMismatch);
    if (phase_ == Phase::Match) return reject(DisconnectReason::MatchInProgress);
    if (static_cast<int>(players_.size()) >= settings_.maxPlayers) {
        // A person takes a bot's place.
        auto bot = std::find_if(players_.rbegin(), players_.rend(), [](const Player& q) { return q.bot; });
        if (bot == players_.rend()) return reject(DisconnectReason::LobbyFull);
        logf("Host: %s makes room for a joining player", bot->name.c_str());
        players_.erase(std::next(bot).base());
        rebuildLobby();
    }

    uint8_t id = 1;
    while (find(id)) ++id;
    Player p;
    p.id = id;
    p.peer = peer;
    players_.push_back(p);
    enet_peer_timeout(peer, 8, 3000, 8000);  // drop silent clients after ~8 s
}

void HostServer::removePlayer(ENetPeer* peer) {
    auto it = std::find_if(players_.begin(), players_.end(), [&](const Player& p) { return p.peer == peer; });
    if (it == players_.end()) return;
    logf("Host: %s left", it->name.empty() ? "(connecting player)" : it->name.c_str());
    players_.erase(it);
    rebuildLobby();
}

void HostServer::handleReceive(Player& p, const uint8_t* data, size_t size) {
    ByteReader r(data, size);
    uint8_t type = 0;
    if (!r.u8(type)) return;

    switch (static_cast<Msg>(type)) {
    case Msg::Hello: {
        std::string name;
        if (!r.str(name) || p.joined) return;
        std::string base = sanitizeName(name, "Player " + std::to_string(p.id + 1));
        std::string unique = base;
        for (int n = 2;; ++n) {
            bool taken = std::any_of(players_.begin(), players_.end(),
                                     [&](const Player& o) { return o.joined && o.name == unique; });
            if (!taken) break;
            unique = base + " (" + std::to_string(n) + ")";
        }
        p.name = unique;
        uint8_t outfit = 0;
        if (r.u8(outfit)) p.outfit = static_cast<uint8_t>(outfit % kMaxOutfits);
        uint8_t l0 = 0, l1 = 1;
        if (r.u8(l0) && r.u8(l1) && l0 != l1) p.loadout = {static_cast<uint8_t>(l0 % kWeaponCount),
                                                          static_cast<uint8_t>(l1 % kWeaponCount)};
        p.joined = true;
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::Welcome));
        w.u8(p.id);
        sendTo(p, w, kChannelReliable, true);
        logf("Host: %s joined as player %u", p.name.c_str(), p.id);
        rebuildLobby();
        break;
    }
    case Msg::SetOutfit: {
        uint8_t outfit = 0;
        if (!p.joined || phase_ != Phase::Lobby || !r.u8(outfit)) return;
        p.outfit = static_cast<uint8_t>(outfit % kMaxOutfits);
        rebuildLobby();
        break;
    }
    case Msg::SetLoadout: {
        uint8_t l0 = 0, l1 = 0;
        if (!p.joined || phase_ != Phase::Lobby || !r.u8(l0) || !r.u8(l1)) return;
        l0 %= kWeaponCount;
        l1 %= kWeaponCount;
        if (l0 == l1) return;
        p.loadout = {l0, l1};
        rebuildLobby();
        break;
    }
    case Msg::SetReady: {
        bool ready = false;
        if (!p.joined || !r.boolean(ready)) return;
        p.ready = ready;
        rebuildLobby();
        break;
    }
    case Msg::Input: {
        uint8_t count = 0;
        if (phase_ != Phase::Match || !r.u8(count) || count > 8) return;
        for (uint8_t i = 0; i < count; ++i) {
            InputCmd cmd;
            if (!read(r, cmd)) return;
            if (cmd.seq <= p.lastQueuedSeq) continue;  // duplicate from redundancy
            p.pending.push_back(cmd);
            p.lastQueuedSeq = cmd.seq;
        }
        while (p.pending.size() > kMaxPendingCmds) p.pending.pop_front();
        break;
    }
    default:
        break;  // ignore unknown messages from newer/older builds
    }
}

void HostServer::service() {
    if (!host_) return;
    ENetEvent ev;
    while (enet_host_service(host_, &ev, 0) > 0) {
        switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT:
            handleConnect(ev.peer, ev.data);
            break;
        case ENET_EVENT_TYPE_RECEIVE:
            if (Player* p = findByPeer(ev.peer)) handleReceive(*p, ev.packet->data, ev.packet->dataLength);
            enet_packet_destroy(ev.packet);
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
            removePlayer(ev.peer);
            break;
        default:
            break;
        }
    }

    if (lobbyDirty_) {
        lobbyDirty_ = false;
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::LobbyState));
        write(w, lobby_);
        for (Player& p : players_)
            if (p.joined) sendTo(p, w, kChannelReliable, true);
    }

    SessionAdvert ad;
    ad.sessionName = lobby_.sessionName;
    ad.version = AT_VERSION_STRING;
    ad.players = static_cast<uint8_t>(players_.size());
    ad.maxPlayers = static_cast<uint8_t>(settings_.maxPlayers);
    ad.gamePort = settings_.port;
    ad.inMatch = phase_ == Phase::Match;
    responder_.service(ad);
    enet_host_flush(host_);
}

void HostServer::respawn(Player& p, size_t spawnIndex) {
    const AbilityState abilities = p.state.abilities;  // cooldowns keep running through death
    p.state = {};
    p.state.abilities = abilities;
    p.history.clear();
    p.state.weapons.loadout = p.loadout;
    p.state.weapons.refill(combat_);
    p.state.grenades = testGrenades_;
    p.health = combat_.health;
    p.respawnTick = 0;
    p.spawnProtected = true;
    p.protectionEndTick = serverTick_ + static_cast<uint32_t>(combat_.spawnProtectionMax * kTickRate);
    p.lastHitBy = {};
    if (!map_.spawns.empty()) {
        const SpawnPoint& s = map_.spawns[spawnIndex % map_.spawns.size()];
        p.state.pos = {s.pos.x, s.pos.y, s.pos.z};
        p.start.spawnPos = p.state.pos;
        p.start.spawnYaw = s.yawDeg * 3.14159265f / 180.0f;
    }
    if (p.bot && botParams_.training && hasPatrol_) {
        p.state.pos = p.start.spawnPos = patrolA_;
        p.health = BotParams::kTrainingHealth;
        p.spawnProtected = false;
        p.brain.setPatrol(patrolA_, patrolB_);
    }
    p.recorder.reset(p.id, serverTick_, p.state.pos);
    if (p.bot) p.brain.onSpawn(p.state.pos, p.start.spawnYaw, serverTick_);
}

void HostServer::setEchoSettings(const EchoSettings& s) {
    echoSettings_ = s;
    echoSettings_.maxActive = std::clamp(echoSettings_.maxActive, 1, 16);
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::EchoSettings));
    write(w, echoSettings_);
    for (Player& p : players_)
        if (p.joined) sendTo(p, w, kChannelReliable, true);
}

std::vector<Echo> HostServer::takeLocalEchoes() {
    std::vector<Echo> out;
    out.swap(localEchoes_);
    return out;
}

bool HostServer::startMatch(const std::string& mapFile, const std::wstring& mapPath, const MoveParams& params,
                            const EchoSettings& echo, const CombatParams& combat, bool debugShowPlayers,
                            std::string& error) {
    std::string bytes;
    if (!readMapBytes(mapPath, bytes) || !loadMap(mapPath, map_)) {
        error = "Could not load map " + mapFile;
        return false;
    }
    world_.build(map_.collisionBoxes());
    params_ = params;
    combat_ = combat;
    echoSettings_ = echo;
    localDamage_.clear();
    localScans_.clear();
    localHitConfirms_.clear();
    kills_.clear();
    debugShowPlayers_ = debugShowPlayers;
    ++matchId_;
    serverTick_ = 0;
    pendingEchoes_.clear();
    localEchoes_.clear();
    grenades_.clear();
    snares_.clear();
    pickupBackTick_.assign(map_.pickups.size(), 0);
    phase_ = Phase::Match;
    hasLocalResult_ = false;
    hasPatrol_ = false;
    rules_.rounds = std::clamp<uint8_t>(rules_.rounds, 1, 9);
    round_ = 1;
    roundWinner_ = 255;
    if (rules_.countdown > 0) {
        matchPhase_ = MatchPhase::Countdown;
        phaseEndTick_ = static_cast<uint32_t>(rules_.countdown * kTickRate);
    } else {
        matchPhase_ = MatchPhase::Playing;
        phaseEndTick_ = rules_.duration > 0 ? static_cast<uint32_t>(rules_.duration * kTickRate) : 0;
    }

    const uint32_t mapHash = fnv1a(bytes.data(), bytes.size());
    for (size_t i = 0; i < players_.size(); ++i) {
        Player& p = players_[i];
        p.pending.clear();
        p.start = {};
        p.kills = p.deaths = p.assists = 0;
        p.roundWins = 0;
        p.clone = {};
        p.state.abilities = {};
        p.score = 0;
        if (p.bot && botParams_.training && !hasPatrol_)
            if (const Player* me = find(kLocalId)) hasPatrol_ = findPatrol(me->state.pos, me->start.spawnYaw);
        if (p.bot) {
            p.lastQueuedSeq = p.lastProcessedSeq = 0;
            p.brain.reset(p.id, matchId_, botParams_);
        }
        respawn(p, i);
        p.start.matchId = matchId_;
        p.start.mapFile = mapFile;
        p.start.mapHash = mapHash;
        p.start.params = params_;
        p.start.debugShowPlayers = debugShowPlayers_;
        p.start.echo = echoSettings_;
        p.start.combat = combat_;
        p.start.loadout = p.loadout;
        p.start.rules = rules_;
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::StartMatch));
        write(w, p.start);
        sendTo(p, w, kChannelReliable, true);
    }
    if (Player* me = find(kLocalId); me && hasPatrol_) {  // the target is straight ahead from the first moment
        const Vec3 d = (patrolA_ + patrolB_) * 0.5f - me->state.pos;
        me->start.spawnYaw = std::atan2(d.x, d.z);
    }
    rebuildLobby();
    broadcastScores();
    logf("Host: match %u started on %s with %zu players", matchId_, map_.name.c_str(), players_.size());
    return true;
}

void HostServer::returnToLobby() {
    phase_ = Phase::Lobby;
    pendingEchoes_.clear();
    localEchoes_.clear();
    for (Player& p : players_) {
        p.pending.clear();
        if (p.id != kLocalId && !p.bot) p.ready = false;
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::ReturnToLobby));
        sendTo(p, w, kChannelReliable, true);
    }
    rebuildLobby();
    logf("Host: returned to lobby");
}

// ============================================================================ match flow

int HostServer::uniqueLeader() const {
    int best = INT32_MIN, leader = -1, count = 0;
    for (const Player& p : players_) {
        if (!p.joined) continue;
        if (p.score > best) {
            best = p.score;
            leader = p.id;
            count = 1;
        } else if (p.score == best) {
            ++count;
        }
    }
    return count == 1 ? leader : -1;
}

void HostServer::stepMatchPhase() {
    switch (matchPhase_) {
    case MatchPhase::Countdown:
        if (serverTick_ >= phaseEndTick_) {
            matchPhase_ = MatchPhase::Playing;
            phaseEndTick_ = rules_.duration > 0 ? serverTick_ + static_cast<uint32_t>(rules_.duration * kTickRate) : 0;
            logf("Host: match %u: go", matchId_);
        }
        break;
    case MatchPhase::Playing:
        if (phaseEndTick_ != 0 && serverTick_ >= phaseEndTick_) {
            if (uniqueLeader() < 0 && rules_.suddenDeath > 0) {
                matchPhase_ = MatchPhase::SuddenDeath;
                phaseEndTick_ = serverTick_ + static_cast<uint32_t>(rules_.suddenDeath * kTickRate);
                logf("Host: match %u: tied at the time limit, sudden death", matchId_);
            } else {
                endRound();
            }
        }
        break;
    case MatchPhase::SuddenDeath:
        if (uniqueLeader() >= 0 || serverTick_ >= phaseEndTick_) endRound();
        break;
    case MatchPhase::RoundOver:
        if (serverTick_ >= phaseEndTick_) startNextRound();
        break;
    case MatchPhase::Over:
        break;
    }
}

int HostServer::roundsLeader() const {
    int best = -1, leader = -1, count = 0;
    for (const Player& p : players_) {
        if (!p.joined) continue;
        if (p.roundWins > best) {
            best = p.roundWins;
            leader = p.id;
            count = 1;
        } else if (p.roundWins == best) {
            ++count;
        }
    }
    return count == 1 ? leader : -1;
}

void HostServer::endRound() {
    const int leader = uniqueLeader();
    roundWinner_ = leader < 0 ? 255 : static_cast<uint8_t>(leader);
    if (rules_.rounds <= 1) return endMatch();
    if (Player* w = leader < 0 ? nullptr : find(static_cast<uint8_t>(leader))) ++w->roundWins;
    broadcastScores();
    const int needed = rules_.rounds / 2 + 1;
    int most = 0;
    for (const Player& p : players_)
        if (p.joined) most = std::max<int>(most, p.roundWins);
    const Player* w = leader < 0 ? nullptr : find(static_cast<uint8_t>(leader));
    logf("Host: match %u: round %u of %u: %s", matchId_, round_, rules_.rounds, w ? (w->name + " wins it").c_str() : "draw");
    if (most >= needed || round_ >= rules_.rounds) return endMatch();
    matchPhase_ = MatchPhase::RoundOver;
    phaseEndTick_ = serverTick_ + std::max<uint32_t>(1, static_cast<uint32_t>(rules_.roundBreak * kTickRate));
    for (Player& p : players_) p.clone.active = false;
}

void HostServer::startNextRound() {
    ++round_;
    grenades_.clear();
    snares_.clear();
    pickupBackTick_.assign(map_.pickups.size(), 0);
    for (size_t i = 0; i < players_.size(); ++i) {
        Player& p = players_[i];
        p.score = 0;
        p.clone = {};
        respawn(p, (i + round_) % std::max<size_t>(1, map_.spawns.size()));
    }
    if (rules_.countdown > 0) {
        matchPhase_ = MatchPhase::Countdown;
        phaseEndTick_ = serverTick_ + static_cast<uint32_t>(rules_.countdown * kTickRate);
    } else {
        matchPhase_ = MatchPhase::Playing;
        phaseEndTick_ = rules_.duration > 0 ? serverTick_ + static_cast<uint32_t>(rules_.duration * kTickRate) : 0;
    }
    broadcastScores();
    logf("Host: match %u: round %u of %u", matchId_, round_, rules_.rounds);
}

void HostServer::endMatch() {
    const bool sudden = matchPhase_ == MatchPhase::SuddenDeath;
    matchPhase_ = MatchPhase::Over;
    phaseEndTick_ = 0;
    for (Player& p : players_) p.clone.active = false;
    MatchResult r;
    r.matchId = matchId_;
    const bool multi = rules_.rounds > 1;
    const int leader = multi ? roundsLeader() : uniqueLeader();
    r.winner = leader < 0 ? 255 : static_cast<uint8_t>(leader);
    r.suddenDeath = sudden;
    r.rounds = rules_.rounds;
    std::vector<const Player*> order;
    for (const Player& p : players_)
        if (p.joined) order.push_back(&p);
    std::stable_sort(order.begin(), order.end(), [multi](const Player* a, const Player* b) {
        if (multi && a->roundWins != b->roundWins) return a->roundWins > b->roundWins;
        if (a->score != b->score) return a->score > b->score;
        if (a->kills != b->kills) return a->kills > b->kills;
        return a->deaths < b->deaths;
    });
    for (const Player* p : order) {
        r.scores.push_back({p->id, p->kills, p->deaths, p->assists, p->score, p->roundWins});
        r.names.push_back(p->name);
    }
    localResult_ = r;
    hasLocalResult_ = true;
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::MatchOver));
    write(w, r);
    for (Player& p : players_)
        if (p.peer && p.joined) sendTo(p, w, kChannelReliable, true);
    const Player* win = leader < 0 ? nullptr : find(static_cast<uint8_t>(leader));
    logf("Host: match %u over: %s%s", matchId_, win ? (win->name + " wins").c_str() : "draw",
         sudden ? " (sudden death)" : "");
    for (const ScoreLine& s : r.scores)
        if (const Player* p = find(s.id))
            logf("  %-16s score %d  kills %u  deaths %u  assists %u", p->name.c_str(), s.score, s.kills, s.deaths, s.assists);
}

bool HostServer::takeLocalResult(MatchResult& out) {
    if (!hasLocalResult_) return false;
    out = localResult_;
    hasLocalResult_ = false;
    return true;
}

void HostServer::submitLocalInput(const InputCmd& cmd) {
    Player* p = find(kLocalId);
    if (!p || phase_ != Phase::Match || cmd.seq <= p->lastQueuedSeq) return;
    p->pending.push_back(cmd);
    p->lastQueuedSeq = cmd.seq;
}

Snapshot HostServer::snapshotFor(uint8_t id) const {
    Snapshot s;
    s.matchId = matchId_;
    s.serverTick = serverTick_;
    for (const Player& p : players_) {
        if (p.id == id) {
            s.ackSeq = p.lastProcessedSeq;
            s.self = p.state;
            s.health = static_cast<uint8_t>(std::clamp(std::ceil(p.health), 0.0f, 255.0f));
            s.spawnProtected = p.spawnProtected;
            s.spawnYaw = p.start.spawnYaw;
            s.phase = matchPhase_;
            s.phaseEndTick = phaseEndTick_;
            s.round = round_;
            s.roundWinner = roundWinner_;
            s.respawnTicks = p.state.alive || p.respawnTick <= serverTick_
                                 ? 0 : static_cast<uint16_t>(std::min<uint32_t>(p.respawnTick - serverTick_, 65535));
        } else {
            if (debugShowPlayers_ && p.joined) s.others.push_back({p.id, p.state.pos});
            if (p.joined && p.state.alive && insideAnySnare(snares_, p.state.pos, combat_.grenadeRadius))
                s.revealed.push_back({p.id, p.state.pos});
        }
    }
    for (size_t i = 0; i < pickupBackTick_.size() && i < 32; ++i)
        if (pickupBackTick_[i] == 0) s.pickups |= 1u << i;
    s.grenades = grenades_;
    s.snares = snares_;
    return s;
}

std::vector<PlayerSnapshot> HostServer::livePositions() const {
    std::vector<PlayerSnapshot> out;
    for (const Player& p : players_) out.push_back({p.id, p.state.pos});
    return out;
}

void HostServer::tick(float dt) {
    if (!host_ || phase_ != Phase::Match) return;
    ++serverTick_;

    stepMatchPhase();
    // Nobody moves, shoots or uses abilities during the countdown and after the end (looking around is fine).
    const bool frozen = matchPhase_ == MatchPhase::Countdown || matchPhase_ == MatchPhase::Over ||
                        matchPhase_ == MatchPhase::RoundOver;

    stepBots();
    std::vector<Echo> recorded;
    for (size_t i = 0; i < players_.size(); ++i) {
        Player& p = players_[i];
        for (size_t n = 0; n < kMaxCmdsPerTick && !p.pending.empty(); ++n) {
            InputCmd cmd = p.pending.front();
            p.pending.pop_front();
            if (frozen) {
                cmd.forward = cmd.right = 0;
                cmd.buttons &= kButtonSlot2;
            }
            p.state.slowed = p.state.alive && insideAnySnare(snares_, p.state.pos, combat_.grenadeRadius);
            const PlayerState before = p.state;
            const PlayerTick t = simulatePlayer(p.state, cmd.toMove(), world_, params_, combat_, dt);
            const bool jumped = (cmd.buttons & kButtonJump) && before.grounded && !p.state.grounded;
            if (p.state.alive) p.recorder.record(serverTick_, before, p.state, cmd.yaw, jumped, echoSettings_, recorded);
            p.lastProcessedSeq = cmd.seq;
            if (t.fired) fireShot(p, cmd, recorded);
            if (t.used.scan) pulseScan(p, recorded);
            if (t.used.clone) startClone(p);
            if (t.threw) throwGrenade(p, cmd);
            if (p.state.alive) {
                p.history.push_back(cmd);
                const size_t keep = static_cast<size_t>(combat_.cloneSeconds * kTickRate + 0.5f);
                while (p.history.size() > keep) p.history.pop_front();
            }
        }
        if (p.state.alive && p.state.pos.y < kKillPlaneY) kill(p, nullptr, 0);
        if (p.spawnProtected && serverTick_ >= p.protectionEndTick) p.spawnProtected = false;
    }
    for (Player& p : players_)
        if (!p.state.alive && p.respawnTick != 0 && serverTick_ >= p.respawnTick) respawn(p, pickSpawn(p));
    stepClones(dt, recorded);
    stepGrenades(dt);
    if (matchPhase_ != MatchPhase::Over && matchPhase_ != MatchPhase::RoundOver) stepPickups();

    // New echoes wait on the host until they are old enough; nobody receives them earlier.
    for (Echo& e : recorded) {
        e.id = nextEchoId_++;
        e.dueTick = e.tick + echoSettings_.delayTicks();
        pendingEchoes_.push_back(std::move(e));
    }
    for (auto it = pendingEchoes_.begin(); it != pendingEchoes_.end();) {
        if (it->dueTick > serverTick_) {
            ++it;
            continue;
        }
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::Echo));
        write(w, *it);
        for (Player& p : players_) {
            if (p.peer && p.joined) sendTo(p, w, kChannelReliable, true);
            if (p.bot) p.brain.seeEcho(*it, serverTick_);
        }
        localEchoes_.push_back(std::move(*it));
        it = pendingEchoes_.erase(it);
    }
    if (localEchoes_.size() > 256) localEchoes_.erase(localEchoes_.begin(), localEchoes_.end() - 256);

    if (serverTick_ % kSnapshotEveryTicks == 0) {
        for (Player& p : players_) {
            if (!p.peer || !p.joined) continue;
            ByteWriter w;
            w.u8(static_cast<uint8_t>(Msg::Snapshot));
            write(w, snapshotFor(p.id));
            sendTo(p, w, kChannelUnreliable, false);
        }
        enet_host_flush(host_);
    }
}

// ============================================================================ combat

size_t HostServer::pickSpawn(const Player& p) const {
    // The spawn farthest from every living opponent (ties: the first).
    size_t best = 0;
    float bestDist = -1;
    for (size_t i = 0; i < map_.spawns.size(); ++i) {
        const Vec3 s{map_.spawns[i].pos.x, map_.spawns[i].pos.y, map_.spawns[i].pos.z};
        float nearest = 1e9f;
        for (const Player& o : players_)
            if (o.id != p.id && o.joined && o.state.alive) nearest = std::min(nearest, length(o.state.pos - s));
        if (nearest > bestDist) {
            bestDist = nearest;
            best = i;
        }
    }
    return best;
}

void HostServer::fireShot(Player& shooter, const InputCmd& cmd, std::vector<Echo>& echoes) {
    shooter.spawnProtected = false;  // attacking ends spawn protection
    const WeaponState& ws = shooter.state.weapons;
    const int weapon = ws.weapon();
    const WeaponDef& def = combat_.weapons[static_cast<size_t>(weapon)];
    const Vec3 eye = shooter.state.pos + Vec3{0, params_.eyeHeight, 0};
    std::vector<Vec3> dirs;
    shotDirections(def, cmd.yaw, cmd.pitch, shotSeed(shooter.id, ws.shots), dirs);

    Echo echo;
    echo.owner = shooter.id;
    echo.type = EchoType::Shot;
    echo.tick = serverTick_;
    echo.pos = shooter.state.pos;
    echo.yaw = cmd.yaw;
    echo.pitch = cmd.pitch;
    echo.detail = static_cast<uint8_t>(weapon);
    const Vec3 fwd = aimDirection(cmd.yaw, cmd.pitch);
    const Vec3 right{std::cos(cmd.yaw), 0, -std::sin(cmd.yaw)};
    echo.path.push_back(eye + fwd * 0.6f + right * 0.18f - Vec3{0, 0.22f, 0});  // roughly the muzzle

    std::array<float, 16> damage{};
    bool head = false, hitAny = false;
    for (const Vec3& d : dirs) {
        const Vec3 end = eye + d * def.range;
        float best = raycastFraction(world_, eye, end);
        Player* victim = nullptr;
        for (Player& q : players_) {
            if (q.id == shooter.id || !q.joined || !q.state.alive) continue;
            const float t = segmentBox(eye, end, playerBox(q.state.pos, params_));
            if (t >= 0 && t < best) {
                best = t;
                victim = &q;
            }
        }
        const Vec3 hit = eye + d * (def.range * best);
        if (echo.path.size() < kMaxEchoPath) echo.path.push_back(hit);
        if (!victim) continue;
        float amount = combat_.damageAt(weapon, def.range * best);
        if (hit.y > victim->state.pos.y + params_.eyeHeight - 0.15f) {  // above the shoulders
            amount *= def.headshot;
            head = head || def.headshot > 1.0f;
        }
        damage[victim->id & 15] += amount;
        hitAny = true;
    }
    echoes.push_back(std::move(echo));
    if (!hitAny) {
        ++shooter.shotsMissed;
        return;
    }

    bool killed = false, damaged = false, shielded = false;
    float dealt = 0;
    for (Player& q : players_) {
        const float amount = damage[q.id & 15];
        if (amount <= 0 || q.id == shooter.id) continue;
        if (q.spawnProtected) {
            shielded = true;
            logf("Hit: %s -> %s (%s) blocked: spawn protection", shooter.name.c_str(), q.name.c_str(),
                 weaponName(weapon));
            continue;
        }
        logf("Hit: %s -> %s (%s) %.0f damage, health %.0f -> %.0f (%u missed shots before)", shooter.name.c_str(),
             q.name.c_str(), weaponName(weapon), amount, q.health,
             std::max(0.0f, q.health - amount), shooter.shotsMissed);
        shooter.shotsMissed = 0;
        if (q.state.alive) dealt += std::min(amount, std::max(0.0f, q.health));
        applyDamage(shooter, q, amount, weapon, echoes);
        damaged = true;
        killed = killed || !q.state.alive;
    }
    // Flags: 1 damage dealt, 2 elimination, 4 headshot, 8 hit a spawn-protected player (no damage).
    const uint8_t flags = static_cast<uint8_t>((damaged ? 1 : 0) | (killed ? 2 : 0) | (head && damaged ? 4 : 0) |
                                               (shielded ? 8 : 0));
    HitConfirm hc;
    hc.flags = flags;
    hc.damage = static_cast<uint8_t>(std::clamp(std::lround(dealt), 0L, 255L));
    if (shooter.id == kLocalId) {
        localHitConfirms_.push_back(hc);
    } else if (shooter.peer) {
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::HitConfirm));
        w.u8(hc.flags);
        w.u8(hc.damage);
        sendTo(shooter, w, kChannelReliable, true);
    }
}

void HostServer::applyDamage(Player& attacker, Player& victim, float amount, int weapon, std::vector<Echo>& echoes) {
    if (!victim.state.alive) return;
    victim.health -= amount;
    victim.lastHitBy[attacker.id & 15] = serverTick_ == 0 ? 1 : serverTick_;
    const bool fatal = victim.health <= 0;

    // The victim learns roughly where the damage came from: true direction +- a random error.
    DamageInfo info;
    info.amount = static_cast<uint8_t>(std::clamp(std::lround(amount), 1L, 255L));
    info.health = static_cast<uint8_t>(std::clamp(std::ceil(std::max(victim.health, 0.0f)), 0.0f, 255.0f));
    const Vec3 to = attacker.state.pos - victim.state.pos;
    jitterState_ = jitterState_ * 1664525u + 1013904223u;
    const float jitter = (static_cast<float>(jitterState_ >> 8) / 16777216.0f * 2.0f - 1.0f) *
                         combat_.directionJitterDeg * 3.14159265f / 180.0f;
    info.fromYaw = std::atan2(to.x, to.z) + jitter;
    info.fatal = fatal;
    info.attacker = fatal ? attacker.id : 255;  // the killer is announced anyway; plain hits stay anonymous
    if (victim.bot) {
        // A bot "hears" the hit like a person reads the damage indicator: a direction, and a distance guess.
        jitterState_ = jitterState_ * 1664525u + 1013904223u;
        const float guess = 0.7f + 0.6f * static_cast<float>(jitterState_ >> 8) / 16777216.0f;
        victim.brain.onDamaged(victim.state.pos + forwardXZ(info.fromYaw) * (lengthXZ(to) * guess), serverTick_);
    }
    if (victim.id == kLocalId) {
        localDamage_.push_back(info);
    } else if (victim.peer) {
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::Damage));
        write(w, info);
        sendTo(victim, w, kChannelReliable, true);
    }

    Echo e;
    e.owner = victim.id;
    e.type = EchoType::Damage;
    e.tick = serverTick_;
    e.pos = victim.state.pos;
    e.yaw = std::atan2(to.x, to.z);  // the body turns towards the hit
    e.detail = fatal ? 1 : 0;
    echoes.push_back(std::move(e));

    if (fatal) kill(victim, &attacker, weapon);
}

void HostServer::kill(Player& victim, Player* killer, int weapon) {
    victim.state.alive = false;
    victim.state.vel = {};
    victim.health = 0;
    victim.respawnTick = serverTick_ + std::max<uint32_t>(1, static_cast<uint32_t>(combat_.respawnDelay * kTickRate));
    ++victim.deaths;

    KillInfo k;
    k.victim = victim.id;
    k.killer = killer ? killer->id : victim.id;
    k.weapon = static_cast<uint8_t>(weapon);
    k.pos = victim.state.pos;
    if (killer && killer->id != victim.id) {
        const Vec3 to = killer->state.pos - victim.state.pos;
        if (std::fabs(to.x) + std::fabs(to.z) > 1e-3f) k.yaw = std::atan2(to.x, to.z);
    }
    if (killer && killer->id != victim.id) {
        ++killer->kills;
        killer->score = static_cast<int16_t>(killer->score + combat_.scoreElimination);
    }
    const uint32_t window = static_cast<uint32_t>(combat_.assistWindow * kTickRate);
    for (Player& a : players_) {
        const uint32_t t = victim.lastHitBy[a.id & 15];
        if (a.id == victim.id || (killer && a.id == killer->id) || t == 0 || serverTick_ - t > window) continue;
        ++a.assists;
        a.score = static_cast<int16_t>(a.score + combat_.scoreAssist);
        k.assists.push_back(a.id);
    }
    victim.lastHitBy = {};
    if (killer && killer->id != victim.id)
        logf("Kill: %s eliminated %s (%s)", killer->name.c_str(), victim.name.c_str(), weaponName(weapon));
    else
        logf("Kill: %s fell out of the map", victim.name.c_str());
    kills_.push_back(k);
    if (kills_.size() > 64) kills_.erase(kills_.begin());
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::Kill));
    write(w, k);
    for (Player& p : players_)
        if (p.peer && p.joined) sendTo(p, w, kChannelReliable, true);
    broadcastScores();
}

void HostServer::broadcastScores() {
    scores_.clear();
    for (const Player& p : players_)
        if (p.joined) scores_.push_back({p.id, p.kills, p.deaths, p.assists, p.score, p.roundWins});
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::Scores));
    write(w, scores_);
    for (Player& p : players_)
        if (p.peer && p.joined) sendTo(p, w, kChannelReliable, true);
}

std::vector<DamageInfo> HostServer::takeLocalDamage() {
    std::vector<DamageInfo> out;
    out.swap(localDamage_);
    return out;
}

std::vector<ScanResult> HostServer::takeLocalScans() {
    std::vector<ScanResult> out;
    out.swap(localScans_);
    return out;
}

bool HostServer::clonePosition(uint8_t id, Vec3& out) const {
    for (const Player& p : players_)
        if (p.id == id && p.clone.active) {
            out = p.clone.state.pos;
            return true;
        }
    return false;
}

// ============================================================================ abilities

// Pulse Scan (GDD 4.3): everything within scanRadius that happened between scanMinAge and scanMaxAge ago,
// through walls, sent to the scanner only. Nothing newer than scanMinAge is ever included.
void HostServer::pulseScan(Player& scanner, std::vector<Echo>& echoes) {
    ScanResult s;
    s.tick = serverTick_;
    s.origin = scanner.state.pos;
    const uint32_t minAge = static_cast<uint32_t>(combat_.scanMinAge * kTickRate + 0.5f);
    const uint32_t maxAge = static_cast<uint32_t>(combat_.scanMaxAge * kTickRate + 0.5f);
    const uint32_t newest = serverTick_ >= minAge ? serverTick_ - minAge : 0;
    const uint32_t oldest = serverTick_ > maxAge ? serverTick_ - maxAge : 0;
    const Vec3 centre = s.origin + Vec3{0, 0.9f, 0};
    auto inRange = [&](Vec3 p) { return length(p + Vec3{0, 0.9f, 0} - centre) <= combat_.scanRadius; };

    // A route from recorded movement: qualifying samples in range, about 5 per second, oldest first.
    auto fromHistory = [&](uint8_t owner, const std::deque<EchoRecorder::Sample>& history, uint8_t detail) {
        Echo e;
        e.owner = owner;
        e.type = EchoType::Move;
        e.detail = detail;
        bool any = false;
        uint32_t lastKept = 0;
        for (const EchoRecorder::Sample& smp : history) {
            if (serverTick_ < minAge || smp.tick < oldest || smp.tick > newest || !inRange(smp.pos)) continue;
            if (any && smp.tick - lastKept < 12) {
                e.pos = smp.pos;  // keep the newest sample as the end point
                e.tick = smp.tick;
                continue;
            }
            if (any) e.path.push_back(e.pos);
            e.pos = smp.pos;
            e.tick = smp.tick;
            lastKept = smp.tick;
            any = true;
        }
        if (!any) return;
        while (e.path.size() >= kMaxEchoPath) e.path.erase(e.path.begin());
        for (size_t k = e.path.size(); k-- > 0;) {
            const Vec3 d = e.pos - e.path[k];
            if (lengthXZ(d) > 0.3f) {
                e.yaw = std::atan2(d.x, d.z);
                break;
            }
        }
        s.echoes.push_back(std::move(e));
    };
    for (const Player& q : players_) {
        if (q.id == scanner.id || !q.joined) continue;
        fromHistory(q.id, q.recorder.history(), 0);
        fromHistory(q.id, q.clone.recorder.history(), 1);
    }
    // Actions recorded but not yet public (shots, hits, jumps, movement), if old enough. Routes and tracers are
    // cut to the scan radius.
    for (const Echo& e : pendingEchoes_) {
        if (serverTick_ < minAge || e.owner == scanner.id || e.tick < oldest || e.tick > newest || !inRange(e.pos) ||
            s.echoes.size() >= 64)
            continue;
        Echo c = e;
        c.path.erase(std::remove_if(c.path.begin(), c.path.end(), [&](const Vec3& p) { return !inRange(p); }),
                     c.path.end());
        if (c.type == EchoType::Shot && (e.path.empty() || !inRange(e.path[0]))) c.path.clear();  // tracer needs its muzzle
        s.echoes.push_back(std::move(c));
    }

    if (scanner.bot) {
        for (const Echo& e : s.echoes) scanner.brain.seeEcho(e, serverTick_);
    } else if (scanner.id == kLocalId) {
        localScans_.push_back(s);
    } else if (scanner.peer) {
        ByteWriter w;
        w.u8(static_cast<uint8_t>(Msg::ScanEchoes));
        write(w, s);
        sendTo(scanner, w, kChannelReliable, true);
    }

    // Using the scan is itself a clue: a pulse where the scanner stood, shown to everyone after the usual delay.
    Echo pulse;
    pulse.owner = scanner.id;
    pulse.type = EchoType::Ability;
    pulse.tick = serverTick_;
    pulse.pos = scanner.state.pos;
    echoes.push_back(std::move(pulse));
}

// Phantom Clone (GDD 4.2): the player's last cloneSeconds of commands, replayed from where they stand now.
// The clone is simulated like a player (it walks around walls and climbs stairs) but cannot be hit; it only
// exists through the echoes it leaves, which carry a subtle tell (detail = 1).
void HostServer::startClone(Player& p) {
    Player::Clone& c = p.clone;
    c.cmds.assign(p.history.begin(), p.history.end());
    c.next = 0;
    c.state = {};
    c.state.pos = p.state.pos;
    c.state.vel = p.state.vel;
    c.state.grounded = p.state.grounded;
    c.recorder.reset(p.id, serverTick_, c.state.pos);
    c.active = !c.cmds.empty();
}

void HostServer::stepClones(float dt, std::vector<Echo>& echoes) {
    for (Player& p : players_) {
        Player::Clone& c = p.clone;
        if (!c.active) continue;
        if (c.next >= c.cmds.size() || c.state.pos.y < kKillPlaneY) {
            c.active = false;
            continue;
        }
        const InputCmd& cmd = c.cmds[c.next++];
        MoveInput m = cmd.toMove();
        m.fire = m.scan = m.clone = m.grenade = false;
        c.state.slowed = insideAnySnare(snares_, c.state.pos, combat_.grenadeRadius);
        const PlayerState before = c.state;
        simulateMove(c.state, m, world_, params_, dt);
        const bool jumped = m.jump && before.grounded && !c.state.grounded;
        const size_t first = echoes.size();
        c.recorder.record(serverTick_, before, c.state, cmd.yaw, jumped, echoSettings_, echoes);
        for (size_t i = first; i < echoes.size(); ++i) echoes[i].detail = 1;  // the tell
    }
}

// ============================================================================ Snare Grenades

void HostServer::throwGrenade(Player& p, const InputCmd& cmd) {
    GrenadeShot g;
    g.id = nextGrenadeId_++;
    if (nextGrenadeId_ == 0) nextGrenadeId_ = 1;
    g.owner = p.id;
    grenadeThrow(p.state.pos, cmd.yaw, cmd.pitch, params_, combat_, world_, g.pos, g.vel);
    grenades_.push_back(g);
    logf("Grenade: %s threw a Snare Grenade (%u left)", p.name.c_str(), p.state.grenades);
}

void HostServer::stepGrenades(float dt) {
    for (auto it = grenades_.begin(); it != grenades_.end();) {
        if (!stepGrenade(*it, world_, params_, combat_, dt) && it->pos.y > kKillPlaneY) {
            ++it;
            continue;
        }
        if (it->pos.y > kKillPlaneY) {  // lost off the map: no zone
            SnareZone z;
            z.id = it->id;
            z.owner = it->owner;
            z.center = it->pos;
            z.startTick = serverTick_;
            z.endTick = serverTick_ + static_cast<uint32_t>(combat_.grenadeDuration * kTickRate);
            snares_.push_back(z);
            logf("Grenade: burst at (%.1f, %.1f, %.1f), zone for %.0f s", z.center.x, z.center.y, z.center.z,
                 combat_.grenadeDuration);
        }
        it = grenades_.erase(it);
    }
    snares_.erase(std::remove_if(snares_.begin(), snares_.end(),
                                 [&](const SnareZone& z) { return z.endTick <= serverTick_; }),
                  snares_.end());
}

void HostServer::stepPickups() {
    for (size_t i = 0; i < pickupBackTick_.size(); ++i) {
        uint32_t& back = pickupBackTick_[i];
        if (back != 0) {
            if (serverTick_ < back) continue;
            back = 0;
        }
        const Vec3 at{map_.pickups[i].x, map_.pickups[i].y, map_.pickups[i].z};
        for (Player& p : players_) {
            if (!p.joined || !p.state.alive || p.state.grenades >= combat_.grenadeMax) continue;
            const Vec3 d = p.state.pos - at;
            if (d.x * d.x + d.z * d.z > 1.1f * 1.1f || d.y < -1.0f || d.y > 1.2f) continue;
            ++p.state.grenades;
            back = serverTick_ + static_cast<uint32_t>(combat_.grenadeRespawn * kTickRate);
            logf("Grenade: %s picked up a Snare Grenade (now %u)", p.name.c_str(), p.state.grenades);
            break;
        }
    }
}

std::vector<HitConfirm> HostServer::takeLocalHitConfirms() {
    std::vector<HitConfirm> out;
    out.swap(localHitConfirms_);
    return out;
}

std::vector<KillInfo> HostServer::takeKills() {
    std::vector<KillInfo> out;
    out.swap(kills_);
    return out;
}

// ============================================================================ bots

int HostServer::botCount() const {
    return static_cast<int>(std::count_if(players_.begin(), players_.end(), [](const Player& p) { return p.bot; }));
}

uint32_t HostServer::botShots() const {
    uint32_t n = 0;
    for (const Player& p : players_)
        if (p.bot) n += p.brain.shotsFired();
    return n;
}

void HostServer::setBots(int count, BotSkill skill, const BotParams& params, int outfitCount) {
    if (phase_ != Phase::Lobby) return;
    botSkill_ = skill;
    botParams_ = params;
    players_.erase(std::remove_if(players_.begin(), players_.end(), [](const Player& p) { return p.bot; }), players_.end());
    static const char* const kNames[] = {"Vega", "Orin", "Kestrel", "Nyx", "Brick", "Juno", "Ash", "Sable", "Rook", "Echo-9"};
    const int room = settings_.maxPlayers - static_cast<int>(players_.size());
    count = std::clamp(count, 0, std::max(0, room));
    uint32_t r = 0x9E3779B9u ^ static_cast<uint32_t>(count * 31 + static_cast<int>(skill));
    auto next = [&r](uint32_t n) {
        r = r * 1664525u + 1013904223u;
        return n ? (r >> 8) % n : 0u;
    };
    for (int i = 0; i < count; ++i) {
        Player b;
        uint8_t id = 1;
        while (find(id)) ++id;
        b.id = id;
        b.bot = true;
        b.joined = true;
        b.ready = true;
        b.name = std::string("Bot ") + kNames[static_cast<size_t>(i) % std::size(kNames)];
        b.outfit = static_cast<uint8_t>(next(static_cast<uint32_t>(std::clamp(outfitCount, 1, kMaxOutfits))));
        if (!botOutfits_.empty()) b.outfit = botOutfits_[b.outfit % botOutfits_.size()];
        b.loadout[0] = static_cast<uint8_t>(next(kWeaponCount));
        b.loadout[1] = static_cast<uint8_t>((b.loadout[0] + 1 + next(kWeaponCount - 1)) % kWeaponCount);
        players_.push_back(b);
    }
    rebuildLobby();
    logf("Host: %d %s bot%s", count, botSkillName(skill), count == 1 ? "" : "s");
}

bool HostServer::findPatrol(Vec3 from, float yaw) {
    const Vec3 eye = from + Vec3{0, params_.eyeHeight, 0};
    for (float half : {4.0f, 3.2f, 2.5f})
        for (float dist : {9.0f, 8.0f, 10.0f, 11.0f, 7.0f, 12.0f, 6.0f, 14.0f})
            for (float turn : {0.0f, 0.3f, -0.3f, 0.6f, -0.6f, 1.0f, -1.0f, 1.5f, -1.5f}) {
                const Vec3 mid = from + forwardXZ(yaw + turn) * dist, side = rightXZ(yaw + turn);
                bool ok = true;
                for (float s = -half - 0.6f; ok && s <= half + 0.6f; s += 0.4f) {
                    const Vec3 p = mid + side * s;
                    ok = !world_.overlapsAny(playerBox(p + Vec3{0, 0.05f, 0}, params_)) &&
                         world_.segmentBlocked(p + Vec3{0, 0.2f, 0}, p - Vec3{0, 0.3f, 0}) &&
                         !world_.segmentBlocked(eye, p + Vec3{0, 0.4f, 0}) && !world_.segmentBlocked(eye, p + Vec3{0, 1.5f, 0});
                }
                if (!ok) continue;
                patrolA_ = mid - side * half;
                patrolB_ = mid + side * half;
                return true;
            }
    logf("Host: no room for a training target here");
    return false;
}

void HostServer::stepBots() {
    BotView v;
    v.tick = serverTick_;
    v.world = &world_;
    v.map = &map_;
    v.move = &params_;
    v.combat = &combat_;
    v.echoDelay = echoSettings_.delay;
    for (Player& p : players_) {
        if (!p.bot) continue;
        v.self = &p.state;
        InputCmd cmd = p.brain.think(v);
        if (p.pending.size() < kMaxPendingCmds) {
            p.pending.push_back(cmd);
            p.lastQueuedSeq = cmd.seq;
        }
    }
}

} // namespace at::net
