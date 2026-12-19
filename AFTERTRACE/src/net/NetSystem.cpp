#include "net/NetSystem.h"
#include "core/Log.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <enet/enet.h>

#include <vector>

namespace at::net {

bool NetSystem::init() {
    if (initialized_) return true;
    if (enet_initialize() != 0) {
        logf("Net: enet_initialize failed");
        return false;
    }
    initialized_ = true;
    return true;
}

NetSystem::~NetSystem() {
    if (initialized_) enet_deinitialize();
}

std::vector<LocalAddress> localIPv4Addresses() {
    std::vector<LocalAddress> out;
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && rc == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    }
    if (rc != NO_ERROR) return out;

    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            char ip[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
            uint32_t addr = ntohl(sin->sin_addr.s_addr);
            if ((addr >> 16) == 0xA9FE) continue;  // 169.254.x.x: no DHCP, not useful
            uint8_t prefix = u->OnLinkPrefixLength;
            uint32_t mask = prefix == 0 ? 0 : (prefix >= 32 ? 0xFFFFFFFFu : ~((1u << (32 - prefix)) - 1));
            LocalAddress la;
            la.ip = ip;
            la.broadcast = htonl(addr | ~mask);
            char name[256] = {};
            WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, sizeof(name), nullptr, nullptr);
            la.adapter = name;
            out.push_back(la);
        }
    }
    return out;
}

double nowSeconds() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}

} // namespace at::net
