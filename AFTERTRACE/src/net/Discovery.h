#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace at::net {

// LAN discovery over UDP broadcast on the discovery port (default 47616).
// Joining players broadcast a small query once a second; hosts answer with a session advert.

struct SessionAdvert {
    std::string sessionName;
    std::string version;
    uint8_t players = 0;
    uint8_t maxPlayers = 0;
    uint16_t gamePort = 0;
    bool inMatch = false;
};

struct DiscoveredSession {
    std::string address;  // host IPv4 as seen by us
    SessionAdvert advert;
    bool compatible = false;  // same game build as ours
    double lastSeen = 0;
};

class DiscoveryResponder {
public:
    ~DiscoveryResponder() { stop(); }
    bool start(uint16_t discoveryPort);
    void stop();
    void service(const SessionAdvert& advert);  // answer pending queries
    bool running() const { return socket_ != ~uintptr_t(0); }

private:
    uintptr_t socket_ = ~uintptr_t(0);
};

class DiscoveryBrowser {
public:
    ~DiscoveryBrowser() { stop(); }
    bool start(uint16_t discoveryPort);
    void stop();
    void service(double now);  // sends queries, collects replies, expires old sessions
    const std::vector<DiscoveredSession>& sessions() const { return sessions_; }

private:
    void sendQuery();

    uintptr_t socket_ = ~uintptr_t(0);
    uint16_t port_ = 0;
    double lastQuery_ = -100;
    std::vector<DiscoveredSession> sessions_;
};

} // namespace at::net
