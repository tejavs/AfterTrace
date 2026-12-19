#pragma once
#include "core/Math.h"
#include "net/ByteStream.h"
#include "sim/Combat.h"
#include "sim/Echo.h"
#include "sim/Grenade.h"
#include "sim/Movement.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace at::net {

constexpr uint16_t kDefaultGamePort = 47615;
constexpr uint16_t kDefaultDiscoveryPort = 47616;
constexpr int kMaxPlayers = 8;
constexpr int kMaxNameLength = 20;
constexpr int kSnapshotEveryTicks = 2;  // 60 Hz simulation -> 30 Hz snapshots
constexpr int kInputRedundancy = 3;     // each input packet repeats the last 3 commands
constexpr int kMaxOutfits = 32;         // character outfit ids are 0..kMaxOutfits-1 (the game knows the names)

enum Channel : uint8_t { kChannelReliable = 0, kChannelUnreliable = 1, kChannelCount = 2 };

uint32_t fnv1a(const void* data, size_t len, uint32_t seed = 2166136261u);
// Identifies the exact game build; sent as the ENet connect data and checked by the host.
uint32_t buildHash();

enum class DisconnectReason : uint32_t {
    None = 0,
    VersionMismatch = 1,
    LobbyFull = 2,
    MatchInProgress = 3,
    HostLeft = 4,
    Timeout = 5,
    BadMessage = 6,
    MapMismatch = 7,
    ConnectFailed = 8,
};
const char* describe(DisconnectReason reason);

enum class Msg : uint8_t {
    Hello = 1,      // C->S  name, outfit
    Welcome,        // S->C  your player id
    LobbyState,     // S->C  session name, map, players
    SetReady,       // C->S  ready flag
    StartMatch,     // S->C  map, movement params, your spawn
    ReturnToLobby,  // S->C
    Input,          // C->S  last few input commands (unreliable)
    Snapshot,       // S->C  authoritative state (unreliable)
    Echo,           // S->C  an echo that has just become old enough to show (reliable)
    EchoSettings,   // S->C  host changed the echo tuning
    SetOutfit,      // C->S  character outfit picked in the lobby
    SetLoadout,     // C->S  the two weapons picked in the lobby
    Damage,         // S->C  you were hit: amount, rough direction, health left
    HitConfirm,     // S->C  your shot hit someone (flags: kill, headshot)
    Kill,           // S->C  everyone: killer, victim, weapon, assists
    Scores,         // S->C  everyone: scoreboard
    ScanEchoes,     // S->C  your Pulse Scan: history within range, at least scanMinAge old
    MatchOver,      // S->C  everyone: the winner and final scores
};

// Match flow (GDD): countdown, timed match, sudden death on a tied top score, results.
struct MatchRules {
    float countdown = 0;    // seconds frozen before the match starts (0 = none)
    float duration = 0;     // seconds of play (0 = no time limit)
    float suddenDeath = 0;  // extra seconds if the top score is tied; the next score wins
    uint8_t rounds = 1;     // 1 = a single timed match; 3 or 5 = most round wins takes the match
    float roundBreak = 5;   // seconds between rounds (results of the round on screen, everyone frozen)
};
// RoundOver: a round of a multi-round match has ended; the next one starts with a countdown.
enum class MatchPhase : uint8_t { Countdown, Playing, SuddenDeath, Over, RoundOver };

// What a Pulse Scan found. Shown at once, through walls, for scanDuration.
struct ScanResult {
    uint32_t tick = 0;  // host tick of the scan
    Vec3 origin;
    std::vector<at::Echo> echoes;
};

enum Buttons : uint8_t {
    kButtonJump = 1 << 0,
    kButtonFire = 1 << 1,
    kButtonSlot2 = 1 << 2,
    kButtonScan = 1 << 3,   // Pulse Scan (one command)
    kButtonClone = 1 << 4,  // Phantom Clone (one command)
    kButtonGrenade = 1 << 5,  // throw a Snare Grenade (one command)
};

// One fixed tick of player intent.
struct InputCmd {
    uint32_t seq = 0;
    int8_t forward = 0;  // -1, 0, 1
    int8_t right = 0;
    float yaw = 0;
    float pitch = 0;
    uint8_t buttons = 0;

    MoveInput toMove() const {
        MoveInput m;
        m.forward = forward;
        m.right = right;
        m.yaw = yaw;
        m.pitch = pitch;
        m.jump = (buttons & kButtonJump) != 0;
        m.fire = (buttons & kButtonFire) != 0;
        m.slot = (buttons & kButtonSlot2) ? 1 : 0;
        m.scan = (buttons & kButtonScan) != 0;
        m.clone = (buttons & kButtonClone) != 0;
        m.grenade = (buttons & kButtonGrenade) != 0;
        return m;
    }
};

struct LobbyPlayer {
    uint8_t id = 0;
    std::string name;
    bool ready = false;
    bool isHost = false;
    bool isBot = false;
    uint8_t outfit = 0;
    std::array<uint8_t, 2> loadout{0, 1};
};

struct LobbyInfo {
    std::string sessionName;
    std::string mapName;
    uint8_t maxPlayers = kMaxPlayers;
    std::vector<LobbyPlayer> players;
};

struct MatchStart {
    uint16_t matchId = 0;
    std::string mapFile;
    uint32_t mapHash = 0;
    MoveParams params;
    Vec3 spawnPos;
    float spawnYaw = 0;
    bool debugShowPlayers = false;
    at::EchoSettings echo;
    at::CombatParams combat;
    std::array<uint8_t, 2> loadout{0, 1};
    MatchRules rules;
};

struct PlayerSnapshot {
    uint8_t id = 0;
    Vec3 pos;
};

struct Snapshot {
    uint16_t matchId = 0;
    uint32_t serverTick = 0;
    uint32_t ackSeq = 0;  // last input command the host has applied for this player
    PlayerState self;
    uint8_t health = 100;
    bool spawnProtected = false;
    uint16_t respawnTicks = 0;  // while dead: ticks until respawn
    float spawnYaw = 0;         // facing at the last spawn (the camera turns this way on respawn)
    std::vector<PlayerSnapshot> others;  // only when the debug "show live players" option is on
    MatchPhase phase = MatchPhase::Playing;
    uint32_t phaseEndTick = 0;  // server tick when this phase ends (0 = open-ended)
    uint8_t round = 1;          // current round (1-based)
    uint8_t roundWinner = 255;  // winner of the round that just ended (255 = draw / none yet)
    // Snare Grenades (everyone sees all of these)
    uint32_t pickups = 0;                 // bit i: the map's pick-up i is there to take
    std::vector<GrenadeShot> grenades;    // in flight (id, owner, pos)
    std::vector<SnareZone> snares;        // active zones
    std::vector<PlayerSnapshot> revealed; // other players standing in a zone: shown live
};

struct DamageInfo {  // to the victim
    uint8_t amount = 0;
    uint8_t health = 0;
    float fromYaw = 0;   // world yaw towards the attacker, deliberately inexact
    uint8_t attacker = 0;
    bool fatal = false;
};

struct HitConfirm {  // to the shooter
    uint8_t flags = 0;   // 1 damage dealt, 2 elimination, 4 headshot, 8 hit a spawn-protected player
    uint8_t damage = 0;  // health actually taken from the target(s) by this shot
};

struct KillInfo {
    uint8_t killer = 0, victim = 0, weapon = 0;
    std::vector<uint8_t> assists;
    Vec3 pos;       // where the victim fell (feet); every PC shows the body there for a few seconds
    float yaw = 0;  // body facing: towards the killer
};

struct ScoreLine {
    uint8_t id = 0;
    uint16_t kills = 0, deaths = 0, assists = 0;
    int16_t score = 0;      // points in the current round (the whole match when there is one round)
    uint8_t roundWins = 0;  // rounds won (multi-round matches)
};

struct MatchResult {
    uint16_t matchId = 0;
    uint8_t winner = 255;     // 255 = draw
    bool suddenDeath = false; // decided in sudden death
    uint8_t rounds = 1;       // rounds in the match (above 1: the winner has the most round wins)
    std::vector<ScoreLine> scores;  // best first
    std::vector<std::string> names; // same order as scores
};
void write(ByteWriter& w, const MatchResult& m);
bool read(ByteReader& r, MatchResult& m);

void write(ByteWriter& w, const Vec3& v);
bool read(ByteReader& r, Vec3& v);
void write(ByteWriter& w, const PlayerState& s);
bool read(ByteReader& r, PlayerState& s);
void write(ByteWriter& w, const MoveParams& p);
bool read(ByteReader& r, MoveParams& p);
void write(ByteWriter& w, const InputCmd& c);
bool read(ByteReader& r, InputCmd& c);
void write(ByteWriter& w, const LobbyInfo& l);
bool read(ByteReader& r, LobbyInfo& l);
void write(ByteWriter& w, const MatchStart& m);
bool read(ByteReader& r, MatchStart& m);
void write(ByteWriter& w, const Snapshot& s);
bool read(ByteReader& r, Snapshot& s);
void write(ByteWriter& w, const at::Echo& e);
bool read(ByteReader& r, at::Echo& e);
void write(ByteWriter& w, const at::EchoSettings& s);
void write(ByteWriter& w, const at::CombatParams& c);
bool read(ByteReader& r, at::CombatParams& c);
void write(ByteWriter& w, const DamageInfo& d);
bool read(ByteReader& r, DamageInfo& d);
void write(ByteWriter& w, const KillInfo& k);
bool read(ByteReader& r, KillInfo& k);
void write(ByteWriter& w, const ScanResult& s);
bool read(ByteReader& r, ScanResult& s);
void write(ByteWriter& w, const std::vector<ScoreLine>& s);
bool read(ByteReader& r, std::vector<ScoreLine>& s);
bool read(ByteReader& r, at::EchoSettings& s);

// Trims, strips non-printable characters and limits length. Empty result -> fallback.
std::string sanitizeName(const std::string& name, const std::string& fallback);

} // namespace at::net
