#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace at::net {

// Initialises ENet (and Winsock) for the lifetime of the object.
class NetSystem {
public:
    bool init();
    ~NetSystem();

private:
    bool initialized_ = false;
};

struct LocalAddress {
    std::string ip;          // dotted IPv4, e.g. "192.168.1.20"
    uint32_t broadcast = 0;  // directed broadcast address, network byte order
    std::string adapter;     // adapter friendly name
};

// IPv4 addresses of active, non-loopback network adapters.
std::vector<LocalAddress> localIPv4Addresses();

double nowSeconds();

} // namespace at::net
