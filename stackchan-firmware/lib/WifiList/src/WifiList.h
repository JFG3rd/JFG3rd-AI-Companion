// WifiList: the head's saved Wi-Fi networks, in the user's preferred order
// (first = preferred), each with an optional fixed address. Pure C++ (no
// Arduino), so it is tested on the host; WifiStore keeps it in NVS.
//
// The same rules as the body display's net_mgr:
//  * a network saved from the web page goes to the top (it is the one wanted now);
//    one seeded from secrets.h goes to the end the first time;
//  * joining: the saved networks the scan saw, in the user's order, then the
//    ones it didn't see (a hidden network, or one the scan missed).
#pragma once

#include <cstddef>
#include <cstdint>

namespace wifi {

constexpr size_t kMaxNetworks = 8;
constexpr size_t kSsidMax     = 33;  // 32 + NUL
constexpr size_t kPassMax     = 65;  // 64 + NUL

struct IpConfig {
    bool use_static  = false;
    uint32_t ip      = 0;  // host order (a.b.c.d = a << 24 ...)
    uint32_t netmask = 0;
    uint32_t gateway = 0;
    uint32_t dns     = 0;  // 0 = the gateway
};

struct Network {
    char ssid[kSsidMax] = "";
    char pass[kPassMax] = "";
    IpConfig ip;
};

// "a.b.c.d" -> host order; false for anything else. And back.
bool parseIp(const char* text, uint32_t& out);
void formatIp(uint32_t ip, char* out, size_t cap);

struct JoinOrder {
    uint8_t index[kMaxNetworks] = {};  // into the list
    bool seen[kMaxNetworks]     = {};  // in the scan (false: tried once, after the others)
    size_t count = 0;
};

class WifiList {
public:
    size_t count() const { return _count; }
    const Network& at(size_t i) const { return _nets[i]; }
    int find(const char* ssid) const;  // -1 if not saved

    // Add or update (password kept as given; a known network keeps its address).
    // front: to the top (the web page), else appended (secrets.h) - an existing
    // entry keeps its place then. When full, the last one makes room.
    bool add(const char* ssid, const char* pass, bool front);
    bool forget(const char* ssid);
    bool move(const char* ssid, size_t to_index);  // 0 = preferred
    bool setIp(const char* ssid, const IpConfig& ip);

    // The order to try: scan_ssids are the networks in range (any order).
    JoinOrder joinOrder(const char* const* scan_ssids, size_t scan_count) const;

    // Fixed-size image for NVS; load() refuses anything that isn't one.
    static constexpr uint8_t kBlobVersion = 1;
    struct Blob {
        uint8_t version = kBlobVersion;
        uint8_t count   = 0;
        Network nets[kMaxNetworks];
    };
    void save(Blob& out) const;
    bool load(const Blob& in);

private:
    Network _nets[kMaxNetworks];
    size_t _count = 0;
};

}  // namespace wifi
