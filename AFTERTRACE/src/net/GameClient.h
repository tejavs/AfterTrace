#pragma once
#include "net/Protocol.h"

#include <deque>
#include <string>

struct _ENetHost;
struct _ENetPeer;

namespace at::net {

// A joining player's connection to the host.
class GameClient {
public:
    enum class State { Idle, Connecting, Lobby, Match, Disconnected };

    ~GameClient() { disconnect(); }
    bool connect(const std::string& address, uint16_t port, const std::string& name, std::string& error,
                 uint32_t versionHash = 0);
    void disconnect();  // graceful, local choice
    void service();     // call every frame

    void setReady(bool ready);
    void setOutfit(uint8_t outfit);  // sent with Hello, and again whenever it changes in the lobby
    void setLoadout(std::array<uint8_t, 2> loadout);  // same, for the two weapons
    void sendInput(const InputCmd& cmd);  // sends with the previous commands for redundancy

    // Local failure (e.g. map mismatch): close the connection and report this reason.
    void fail(DisconnectReason reason);

    State state() const { return state_; }
    DisconnectReason reason() const { return reason_; }
    uint8_t localId() const { return localId_; }
    const LobbyInfo& lobby() const { return lobby_; }
    uint32_t rttMs() const;

    bool takeMatchStart(MatchStart& out);
    bool takeReturnToLobby();
    bool takeSnapshot(Snapshot& out);  // newest unprocessed snapshot
    std::vector<Echo> takeEchoes();
    bool takeEchoSettings(EchoSettings& out);
    std::vector<DamageInfo> takeDamage();
    std::vector<ScanResult> takeScans();
    bool takeMatchResult(MatchResult& out);
    std::vector<HitConfirm> takeHitConfirms();
    std::vector<KillInfo> takeKills();
    const std::vector<ScoreLine>& scores() const { return scores_; }

private:
    void handleReceive(const uint8_t* data, size_t size);
    void send(const ByteWriter& w, uint8_t channel, bool reliable);
    void closeHost();

    _ENetHost* host_ = nullptr;
    _ENetPeer* peer_ = nullptr;
    State state_ = State::Idle;
    DisconnectReason reason_ = DisconnectReason::None;
    std::string name_;
    uint8_t outfit_ = 0;
    std::array<uint8_t, 2> loadout_{0, 1};
    std::vector<DamageInfo> damage_;
    std::vector<ScanResult> scans_;
    MatchResult result_;
    bool hasResult_ = false;
    std::vector<HitConfirm> hitConfirms_;
    std::vector<KillInfo> kills_;
    std::vector<ScoreLine> scores_;
    double connectStarted_ = 0;
    bool transportConnected_ = false;
    uint8_t localId_ = 0;
    LobbyInfo lobby_;

    bool hasMatchStart_ = false;
    MatchStart matchStart_;
    bool returnToLobby_ = false;
    bool hasSnapshot_ = false;
    Snapshot snapshot_;
    uint16_t currentMatchId_ = 0;
    std::deque<InputCmd> recentInputs_;
    std::vector<Echo> echoes_;
    bool hasEchoSettings_ = false;
    EchoSettings echoSettings_;
};

} // namespace at::net
