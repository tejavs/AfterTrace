#include "net/Discovery.h"
#include "core/Log.h"
#include "net/ByteStream.h"
#include "net/NetSystem.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>

namespace at::net {

namespace {

constexpr uint32_t kQueryMagic = 0x51445441;  // "ATDQ"
constexpr uint32_t kReplyMagic = 0x52445441;  // "ATDR"
constexpr double kQueryInterval = 1.0;
constexpr double kSessionExpiry = 3.5;

SOCKET toSocket(uintptr_t s) { return static_cast<SOCKET>(s); }

SOCKET openUdp(uint16_t bindPort, bool broadcast) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return s;
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    if (broadcast) {
        BOOL on = TRUE;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(bindPort);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

} // namespace

// ---------------------------------------------------------------- responder (host side)

bool DiscoveryResponder::start(uint16_t discoveryPort) {
    stop();
    SOCKET s = openUdp(discoveryPort, false);
    if (s == INVALID_SOCKET) {
        logf("Discovery: could not bind port %u (another host on this PC?). Direct IP join still works.",
             discoveryPort);
        return false;
    }
    socket_ = static_cast<uintptr_t>(s);
    return true;
}

void DiscoveryResponder::stop() {
    if (running()) closesocket(toSocket(socket_));
    socket_ = ~uintptr_t(0);
}

void DiscoveryResponder::service(const SessionAdvert& advert) {
    if (!running()) return;
    for (int i = 0; i < 32; ++i) {
        uint8_t buf[512];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(toSocket(socket_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                         reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) break;
        ByteReader r(buf, static_cast<size_t>(n));
        uint32_t magic = 0;
        if (!r.u32(magic) || magic != kQueryMagic) continue;

        ByteWriter w;
        w.u32(kReplyMagic);
        w.str(advert.version);
        w.str(advert.sessionName);
        w.u8(advert.players);
        w.u8(advert.maxPlayers);
        w.u16(advert.gamePort);
        w.boolean(advert.inMatch);
        sendto(toSocket(socket_), reinterpret_cast<const char*>(w.data().data()), static_cast<int>(w.data().size()),
               0, reinterpret_cast<sockaddr*>(&from), fromLen);
    }
}

// ---------------------------------------------------------------- browser (joining side)

bool DiscoveryBrowser::start(uint16_t discoveryPort) {
    stop();
    port_ = discoveryPort;
    SOCKET s = openUdp(0, true);
    if (s == INVALID_SOCKET) {
        logf("Discovery: could not open browse socket");
        return false;
    }
    socket_ = static_cast<uintptr_t>(s);
    sessions_.clear();
    lastQuery_ = -100;
    return true;
}

void DiscoveryBrowser::stop() {
    if (socket_ != ~uintptr_t(0)) closesocket(toSocket(socket_));
    socket_ = ~uintptr_t(0);
}

void DiscoveryBrowser::sendQuery() {
    ByteWriter w;
    w.u32(kQueryMagic);
    auto sendTo = [&](uint32_t addrNetOrder) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = addrNetOrder;
        to.sin_port = htons(port_);
        sendto(toSocket(socket_), reinterpret_cast<const char*>(w.data().data()), static_cast<int>(w.data().size()),
               0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    };
    // Limited broadcast, each adapter's subnet broadcast (PCs with several adapters), and this PC.
    sendTo(htonl(INADDR_BROADCAST));
    for (const LocalAddress& a : localIPv4Addresses()) sendTo(a.broadcast);
    sendTo(htonl(INADDR_LOOPBACK));
}

void DiscoveryBrowser::service(double now) {
    if (socket_ == ~uintptr_t(0)) return;
    if (now - lastQuery_ >= kQueryInterval) {
        sendQuery();
        lastQuery_ = now;
    }
    for (int i = 0; i < 64; ++i) {
        uint8_t buf[512];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(toSocket(socket_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                         reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) break;
        ByteReader r(buf, static_cast<size_t>(n));
        uint32_t magic = 0;
        SessionAdvert ad;
        if (!(r.u32(magic) && magic == kReplyMagic && r.str(ad.version) && r.str(ad.sessionName) &&
              r.u8(ad.players) && r.u8(ad.maxPlayers) && r.u16(ad.gamePort) && r.boolean(ad.inMatch)))
            continue;

        char ip[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
        std::string address = ip;
        // The same host answers on loopback and on its LAN address: prefer the LAN address.
        if (address == "127.0.0.1") {
            for (const LocalAddress& a : localIPv4Addresses()) {
                address = a.ip;
                break;
            }
        }

        auto it = std::find_if(sessions_.begin(), sessions_.end(), [&](const DiscoveredSession& s) {
            return s.address == address && s.advert.gamePort == ad.gamePort;
        });
        if (it == sessions_.end()) {
            sessions_.push_back({});
            it = sessions_.end() - 1;
        }
        it->address = address;
        it->advert = ad;
        it->compatible = ad.version == AT_VERSION_STRING;
        it->lastSeen = now;
    }
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                   [&](const DiscoveredSession& s) { return now - s.lastSeen > kSessionExpiry; }),
                    sessions_.end());
}

} // namespace at::net
