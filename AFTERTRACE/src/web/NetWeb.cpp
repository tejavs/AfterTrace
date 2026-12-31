// The bots-only web version has no network: matches run inside the page through the same HostServer.
// These stand in for ENet, NetSystem and LAN discovery until the web version gets online play.
#include "net/Discovery.h"
#include "net/NetSystem.h"

#include <emscripten.h>
#include <enet/enet.h>

#include <cstdlib>

extern "C" {
int enet_initialize(void) { return 0; }
void enet_deinitialize(void) {}
ENetHost* enet_host_create(const ENetAddress*, size_t, size_t, enet_uint32, enet_uint32) {
    return static_cast<ENetHost*>(std::calloc(1, sizeof(ENetHost)));
}
void enet_host_destroy(ENetHost* h) { std::free(h); }
ENetPeer* enet_host_connect(ENetHost*, const ENetAddress*, size_t, enet_uint32) { return nullptr; }
int enet_host_service(ENetHost*, ENetEvent*, enet_uint32) { return 0; }
void enet_host_flush(ENetHost*) {}
int enet_address_set_host(ENetAddress*, const char*) { return -1; }
int enet_address_set_host_ip(ENetAddress*, const char*) { return -1; }
ENetPacket* enet_packet_create(const void*, size_t, enet_uint32) { return nullptr; }
void enet_packet_destroy(ENetPacket*) {}
int enet_peer_send(ENetPeer*, enet_uint8, ENetPacket*) { return -1; }
void enet_peer_disconnect(ENetPeer*, enet_uint32) {}
void enet_peer_disconnect_later(ENetPeer*, enet_uint32) {}
void enet_peer_timeout(ENetPeer*, enet_uint32, enet_uint32, enet_uint32) {}
}

namespace at::net {

bool NetSystem::init() { return initialized_ = true; }
NetSystem::~NetSystem() = default;
std::vector<LocalAddress> localIPv4Addresses() { return {}; }
double nowSeconds() { return emscripten_get_now() / 1000.0; }

bool DiscoveryResponder::start(uint16_t) { return false; }
void DiscoveryResponder::stop() {}
void DiscoveryResponder::service(const SessionAdvert&) {}
bool DiscoveryBrowser::start(uint16_t) { return false; }
void DiscoveryBrowser::stop() {}
void DiscoveryBrowser::service(double) {}

} // namespace at::net
