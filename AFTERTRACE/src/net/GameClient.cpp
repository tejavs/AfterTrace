#include "net/GameClient.h"
#include "core/Log.h"
#include "net/NetSystem.h"

#include <enet/enet.h>

namespace at::net {

namespace {
constexpr double kConnectTimeoutSeconds = 6.0;
}

bool GameClient::connect(const std::string& address, uint16_t port, const std::string& name, std::string& error,
                         uint32_t versionHash) {
    disconnect();
    reason_ = DisconnectReason::None;
    host_ = enet_host_create(nullptr, 1, kChannelCount, 0, 0);
    if (!host_) {
        error = "Could not open a network socket.";
        return false;
    }
    ENetAddress addr{};
    addr.port = port;
    if (enet_address_set_host_ip(&addr, address.c_str()) != 0 && enet_address_set_host(&addr, address.c_str()) != 0) {
        error = "\"" + address + "\" is not a valid IP address.";
        closeHost();
        return false;
    }
    peer_ = enet_host_connect(host_, &addr, kChannelCount, versionHash ? versionHash : buildHash());
    if (!peer_) {
        error = "Could not start the connection.";
        closeHost();
        return false;
    }
    name_ = name;
    state_ = State::Connecting;
    transportConnected_ = false;
    connectStarted_ = nowSeconds();
    lobby_ = {};
    hasMatchStart_ = returnToLobby_ = hasSnapshot_ = false;
    recentInputs_.clear();
    logf("Client: connecting to %s:%u", address.c_str(), port);
    return true;
}

void GameClient::closeHost() {
    if (host_) enet_host_destroy(host_);
    host_ = nullptr;
    peer_ = nullptr;
}

void GameClient::disconnect() {
    if (peer_ && transportConnected_) {
        enet_peer_disconnect(peer_, 0);
        ENetEvent ev;
        double until = nowSeconds() + 0.25;
        while (nowSeconds() < until && enet_host_service(host_, &ev, 10) >= 0) {
            if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
            if (ev.type == ENET_EVENT_TYPE_DISCONNECT) break;
        }
    }
    closeHost();
    if (state_ != State::Disconnected) state_ = State::Idle;
}

void GameClient::fail(DisconnectReason reason) {
    disconnect();
    reason_ = reason;
    state_ = State::Disconnected;
}

uint32_t GameClient::rttMs() const { return peer_ ? peer_->roundTripTime : 0; }

void GameClient::send(const ByteWriter& w, uint8_t channel, bool reliable) {
    if (!peer_ || !transportConnected_) return;
    ENetPacket* packet = enet_packet_create(w.data().data(), w.data().size(), reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    if (enet_peer_send(peer_, channel, packet) != 0) enet_packet_destroy(packet);
}

void GameClient::setReady(bool ready) {
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::SetReady));
    w.boolean(ready);
    send(w, kChannelReliable, true);
}

void GameClient::setOutfit(uint8_t outfit) {
    outfit_ = static_cast<uint8_t>(outfit % kMaxOutfits);
    if (state_ != State::Lobby) return;
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::SetOutfit));
    w.u8(outfit_);
    send(w, kChannelReliable, true);
}

void GameClient::setLoadout(std::array<uint8_t, 2> loadout) {
    if (loadout[0] == loadout[1] || loadout[0] >= kWeaponCount || loadout[1] >= kWeaponCount) return;
    loadout_ = loadout;
    if (state_ != State::Lobby) return;
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::SetLoadout));
    w.u8(loadout_[0]);
    w.u8(loadout_[1]);
    send(w, kChannelReliable, true);
}

std::vector<DamageInfo> GameClient::takeDamage() {
    std::vector<DamageInfo> out;
    out.swap(damage_);
    return out;
}

bool GameClient::takeMatchResult(MatchResult& out) {
    if (!hasResult_) return false;
    out = result_;
    hasResult_ = false;
    return true;
}

std::vector<ScanResult> GameClient::takeScans() {
    std::vector<ScanResult> out;
    out.swap(scans_);
    return out;
}

std::vector<HitConfirm> GameClient::takeHitConfirms() {
    std::vector<HitConfirm> out;
    out.swap(hitConfirms_);
    return out;
}

std::vector<KillInfo> GameClient::takeKills() {
    std::vector<KillInfo> out;
    out.swap(kills_);
    return out;
}

void GameClient::sendInput(const InputCmd& cmd) {
    recentInputs_.push_back(cmd);
    while (recentInputs_.size() > static_cast<size_t>(kInputRedundancy)) recentInputs_.pop_front();
    ByteWriter w;
    w.u8(static_cast<uint8_t>(Msg::Input));
    w.u8(static_cast<uint8_t>(recentInputs_.size()));
    for (const InputCmd& c : recentInputs_) write(w, c);
    send(w, kChannelUnreliable, false);
    if (host_) enet_host_flush(host_);
}

void GameClient::handleReceive(const uint8_t* data, size_t size) {
    ByteReader r(data, size);
    uint8_t type = 0;
    if (!r.u8(type)) return;
    switch (static_cast<Msg>(type)) {
    case Msg::Welcome:
        if (r.u8(localId_) && state_ == State::Connecting) {
            state_ = State::Lobby;
            logf("Client: joined lobby as player %u", localId_);
        }
        break;
    case Msg::LobbyState: {
        LobbyInfo l;
        if (read(r, l)) lobby_ = l;
        break;
    }
    case Msg::StartMatch: {
        MatchStart m;
        if (!read(r, m)) return;
        matchStart_ = m;
        hasMatchStart_ = true;
        hasSnapshot_ = false;
        currentMatchId_ = m.matchId;
        recentInputs_.clear();
        damage_.clear();
        scans_.clear();
        hasResult_ = false;
        hitConfirms_.clear();
        kills_.clear();
        scores_.clear();
        state_ = State::Match;
        break;
    }
    case Msg::Damage: {
        DamageInfo d;
        if (state_ == State::Match && read(r, d) && damage_.size() < 64) {
            logf("Client: took %u damage, health %u%s", d.amount, d.health, d.fatal ? " (eliminated)" : "");
            damage_.push_back(d);
        }
        break;
    }
    case Msg::MatchOver: {
        MatchResult m;
        if (state_ == State::Match && read(r, m) && m.matchId == currentMatchId_) {
            result_ = std::move(m);
            hasResult_ = true;
        }
        break;
    }
    case Msg::ScanEchoes: {
        ScanResult s;
        if (state_ == State::Match && read(r, s) && scans_.size() < 8) scans_.push_back(std::move(s));
        break;
    }
    case Msg::HitConfirm: {
        HitConfirm hc;
        if (state_ == State::Match && r.u8(hc.flags) && r.u8(hc.damage) && hitConfirms_.size() < 64) {
            logf("Client: my shot hit (%s %u%s%s)", hc.flags & 8 ? "target spawn-protected, no damage" : "damage",
                 hc.damage, hc.flags & 4 ? ", head" : "", hc.flags & 2 ? ", elimination" : "");
            hitConfirms_.push_back(hc);
        }
        break;
    }
    case Msg::Kill: {
        KillInfo k;
        if (state_ == State::Match && read(r, k) && kills_.size() < 64) kills_.push_back(std::move(k));
        break;
    }
    case Msg::Scores: {
        std::vector<ScoreLine> s;
        if (read(r, s)) scores_ = std::move(s);
        break;
    }
    case Msg::ReturnToLobby:
        returnToLobby_ = true;
        hasSnapshot_ = false;
        recentInputs_.clear();
        if (state_ == State::Match) state_ = State::Lobby;
        break;
    case Msg::Echo: {
        Echo e;
        if (state_ == State::Match && read(r, e)) echoes_.push_back(std::move(e));
        if (echoes_.size() > 256) echoes_.erase(echoes_.begin());
        break;
    }
    case Msg::EchoSettings: {
        EchoSettings s;
        if (read(r, s)) {
            echoSettings_ = s;
            hasEchoSettings_ = true;
        }
        break;
    }
    case Msg::Snapshot: {
        Snapshot s;
        if (state_ != State::Match || !read(r, s) || s.matchId != currentMatchId_) return;
        if (!hasSnapshot_ || s.serverTick > snapshot_.serverTick) {
            snapshot_ = s;
            hasSnapshot_ = true;
        }
        break;
    }
    default:
        break;
    }
}

void GameClient::service() {
    if (!host_) return;
    ENetEvent ev;
    while (host_ && enet_host_service(host_, &ev, 0) > 0) {
        switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT: {
            transportConnected_ = true;
            enet_peer_timeout(peer_, 8, 3000, 8000);
            ByteWriter w;
            w.u8(static_cast<uint8_t>(Msg::Hello));
            w.str(name_);
            w.u8(outfit_);
            w.u8(loadout_[0]);
            w.u8(loadout_[1]);
            send(w, kChannelReliable, true);
            break;
        }
        case ENET_EVENT_TYPE_RECEIVE:
            handleReceive(ev.packet->data, ev.packet->dataLength);
            enet_packet_destroy(ev.packet);
            break;
        case ENET_EVENT_TYPE_DISCONNECT: {
            auto r = static_cast<DisconnectReason>(ev.data);
            if (r == DisconnectReason::None)
                r = transportConnected_ ? DisconnectReason::Timeout : DisconnectReason::ConnectFailed;
            logf("Client: disconnected (%s)", describe(r));
            closeHost();
            reason_ = r;
            state_ = State::Disconnected;
            return;
        }
        default:
            break;
        }
    }
    if (state_ == State::Connecting && nowSeconds() - connectStarted_ > kConnectTimeoutSeconds) {
        logf("Client: connection timed out");
        closeHost();
        reason_ = DisconnectReason::ConnectFailed;
        state_ = State::Disconnected;
    }
}

bool GameClient::takeMatchStart(MatchStart& out) {
    if (!hasMatchStart_) return false;
    out = matchStart_;
    hasMatchStart_ = false;
    return true;
}

bool GameClient::takeReturnToLobby() {
    bool r = returnToLobby_;
    returnToLobby_ = false;
    return r;
}

std::vector<Echo> GameClient::takeEchoes() {
    std::vector<Echo> out;
    out.swap(echoes_);
    return out;
}

bool GameClient::takeEchoSettings(EchoSettings& out) {
    if (!hasEchoSettings_) return false;
    out = echoSettings_;
    hasEchoSettings_ = false;
    return true;
}

bool GameClient::takeSnapshot(Snapshot& out) {
    if (!hasSnapshot_) return false;
    out = snapshot_;
    hasSnapshot_ = false;
    return true;
}

} // namespace at::net
