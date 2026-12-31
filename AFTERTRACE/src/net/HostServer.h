#pragma once
#include "net/Bot.h"
#include "net/Discovery.h"
#include "net/Protocol.h"
#include "sim/Collision.h"
#include "sim/Map.h"

#include <deque>
#include <string>
#include <vector>

struct _ENetHost;
struct _ENetPeer;

namespace at::net {

struct HostSettings {
    uint16_t port = kDefaultGamePort;
    uint16_t discoveryPort = kDefaultDiscoveryPort;
    int maxPlayers = kMaxPlayers;
    std::string hostName = "Host";
    uint8_t hostOutfit = 0;
    std::array<uint8_t, 2> hostLoadout{0, 1};
    uint32_t versionHash = 0;  // 0 = this build
    bool practice = false;     // single player against bots: hidden from the LAN, nobody can join
};

// The host's authoritative game: lobby, player list, movement of every player, snapshots.
// The host's own player (id 0) has no network peer; its inputs come from submitLocalInput().
class HostServer {
public:
    enum class Phase { Lobby, Match };

    ~HostServer() { stop(); }
    bool start(const HostSettings& settings, std::string& error);
    void stop();  // tells every client the host left

    void service();          // network events; call every frame
    void tick(float dt);     // fixed rate: simulate players, send snapshots

    bool startMatch(const std::string& mapFile, const std::wstring& mapPath, const MoveParams& params,
                    const EchoSettings& echo, const CombatParams& combat, bool debugShowPlayers, std::string& error);

    // Echo tuning can be changed live by the host; clients are told immediately.
    void setEchoSettings(const EchoSettings& s);
    const EchoSettings& echoSettings() const { return echoSettings_; }
    // Echoes that became due since the last call (for the host's own screen).
    std::vector<Echo> takeLocalEchoes();
    uint32_t serverTick() const { return serverTick_; }
    void returnToLobby();
    // Countdown / time limit / sudden death for the next matches (defaults: none, no time limit).
    void setMatchRules(const MatchRules& r) { rules_ = r; }
    MatchPhase matchPhase() const { return matchPhase_; }
    uint32_t phaseEndTick() const { return phaseEndTick_; }
    uint8_t round() const { return round_; }              // current round (1-based)
    uint8_t roundWinner() const { return roundWinner_; }  // winner of the last finished round (255 = draw)
    bool takeLocalResult(MatchResult& out);  // the host's own copy of MatchOver
    // Lobby: the host's own outfit, and the map shown in the lobby (startMatch uses its own argument).
    void setLocalOutfit(uint8_t outfit);
    void setLocalLoadout(std::array<uint8_t, 2> loadout);
    void setLobbyMapName(const std::string& name);
    // Bots (lobby only): replaces the current bots with `count` new ones (capped by free slots).
    // outfitCount: how many character outfits the game has (bots pick one at random).
    void setBots(int count, BotSkill skill, const BotParams& params, int outfitCount);
    void setBotOutfits(std::vector<uint8_t> allowed) { botOutfits_ = std::move(allowed); }  // for the next setBots; empty = any
    int botCount() const;
    BotSkill botSkill() const { return botSkill_; }
    bool practice() const { return settings_.practice; }
    uint32_t botShots() const;  // testing: shots all bots have fired this match

    void submitLocalInput(const InputCmd& cmd);
    Snapshot snapshotFor(uint8_t id) const;
    std::vector<PlayerSnapshot> livePositions() const;  // debug view only

    // Combat events for the host's own screen (clients get them as messages).
    std::vector<DamageInfo> takeLocalDamage();
    std::vector<ScanResult> takeLocalScans();
    // Testing: where a player's Phantom Clone is (false if none is running).
    bool clonePosition(uint8_t id, Vec3& out) const;
    // Testing: active Snare zones and grenades in flight.
    const std::vector<SnareZone>& snares() const { return snares_; }
    const std::vector<GrenadeShot>& grenadesInFlight() const { return grenades_; }
    void setTestGrenades(int n) { testGrenades_ = static_cast<uint8_t>(n < 0 ? 0 : n > 9 ? 9 : n); }  // testing
    std::vector<HitConfirm> takeLocalHitConfirms();
    std::vector<KillInfo> takeKills();            // every kill, for the kill feed
    const std::vector<ScoreLine>& scores() const { return scores_; }

    Phase phase() const { return phase_; }
    bool allClientsReady() const;
    const LobbyInfo& lobby() const { return lobby_; }
    const MatchStart& matchStartFor(uint8_t id) const;
    int playerCount() const { return static_cast<int>(players_.size()); }
    uint16_t port() const { return settings_.port; }
    bool discoveryActive() const { return responder_.running(); }
    static constexpr uint8_t kLocalId = 0;

private:
    struct Player {
        uint8_t id = 0;
        std::string name;
        bool ready = false;
        bool joined = false;  // Hello received
        uint8_t outfit = 0;
        std::array<uint8_t, 2> loadout{0, 1};
        // Combat (host authoritative)
        float health = 100;
        bool spawnProtected = false;
        uint32_t protectionEndTick = 0;
        uint32_t respawnTick = 0;                  // while dead
        std::array<uint32_t, 16> lastHitBy{};      // by attacker id: tick of their last damage (0 = none)
        uint16_t kills = 0, deaths = 0, assists = 0;
        int16_t score = 0;         // this round
        uint8_t roundWins = 0;
        _ENetPeer* peer = nullptr;
        bool bot = false;  // played by the host (no peer); `brain` makes its input commands
        BotBrain brain;
        PlayerState state;
        std::deque<InputCmd> pending;
        uint32_t lastQueuedSeq = 0;
        uint32_t lastProcessedSeq = 0;
        MatchStart start;
        EchoRecorder recorder;
        uint32_t shotsMissed = 0;       // for the log
        std::deque<InputCmd> history;  // commands applied while alive, newest last (Phantom Clone replays them)
        // Phantom Clone: a replay of `history` from where the player stood, seen only through its echoes.
        struct Clone {
            bool active = false;
            PlayerState state;
            std::vector<InputCmd> cmds;
            size_t next = 0;
            EchoRecorder recorder;
        } clone;
    };

    Player* find(uint8_t id);
    const Player* find(uint8_t id) const;
    Player* findByPeer(_ENetPeer* peer);
    void handleConnect(_ENetPeer* peer, uint32_t data);
    void handleReceive(Player& p, const uint8_t* data, size_t size);
    void removePlayer(_ENetPeer* peer);
    void rebuildLobby();
    void sendTo(Player& p, const ByteWriter& w, uint8_t channel, bool reliable);
    void respawn(Player& p, size_t spawnIndex);
    size_t pickSpawn(const Player& p) const;
    void fireShot(Player& shooter, const InputCmd& cmd, std::vector<Echo>& echoes);
    void applyDamage(Player& attacker, Player& victim, float amount, int weapon, std::vector<Echo>& echoes);
    void kill(Player& victim, Player* killer, int weapon);
    void stepMatchPhase();
    int uniqueLeader() const;  // id of the only player with the top score, or -1 when tied
    int roundsLeader() const;  // id of the only player with the most round wins, or -1
    void endRound();
    void startNextRound();
    void endMatch();
    void broadcastScores();
    void pulseScan(Player& scanner, std::vector<Echo>& echoes);
    void startClone(Player& p);
    void stepClones(float dt, std::vector<Echo>& echoes);
    void throwGrenade(Player& p, const InputCmd& cmd);
    void stepGrenades(float dt);
    void stepPickups();

    HostSettings settings_;
    _ENetHost* host_ = nullptr;
    DiscoveryResponder responder_;
    std::vector<Player> players_;
    LobbyInfo lobby_;
    std::string lobbyMapName_;
    Phase phase_ = Phase::Lobby;
    bool lobbyDirty_ = false;

    MapData map_;
    CollisionWorld world_;
    MoveParams params_;
    CombatParams combat_;
    std::vector<ScoreLine> scores_;
    std::vector<DamageInfo> localDamage_;
    std::vector<ScanResult> localScans_;
    std::vector<HitConfirm> localHitConfirms_;
    std::vector<KillInfo> kills_;
    uint32_t jitterState_ = 12345;
    uint16_t matchId_ = 0;
    MatchRules rules_;
    MatchPhase matchPhase_ = MatchPhase::Playing;
    uint32_t phaseEndTick_ = 0;
    uint8_t round_ = 1;
    uint8_t roundWinner_ = 255;
    MatchResult localResult_;
    bool hasLocalResult_ = false;
    uint32_t serverTick_ = 0;
    bool debugShowPlayers_ = false;
    // Snare Grenades
    std::vector<GrenadeShot> grenades_;
    std::vector<SnareZone> snares_;
    std::vector<uint32_t> pickupBackTick_;  // per map pick-up: 0 = there, else the tick it comes back
    uint16_t nextGrenadeId_ = 1;
    uint8_t testGrenades_ = 0;  // testing: grenades given at every spawn
    // Bots
    BotSkill botSkill_ = BotSkill::Normal;
    BotParams botParams_;
    std::vector<uint8_t> botOutfits_;
    void stepBots();
    // Training: a stretch in front of the host's own player where a target can walk in full view.
    bool findPatrol(Vec3 from, float yaw);
    Vec3 patrolA_, patrolB_;
    bool hasPatrol_ = false;

    EchoSettings echoSettings_;
    std::vector<Echo> pendingEchoes_;  // recorded, not yet old enough to show
    std::vector<Echo> localEchoes_;    // due, waiting for the host's own screen
    uint32_t nextEchoId_ = 1;
};

} // namespace at::net
