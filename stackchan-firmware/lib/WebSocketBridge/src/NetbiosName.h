// NetbiosName: answers NetBIOS name queries for the head (the name Windows, macOS and many
// routers show), like Arduino's NetBIOS library, but replies to the port the question came
// from: that library always answers to port 137, which only Windows listens on (macOS and
// most tools ask from another port and never hear back, 2026-12-04).
#pragma once

#include <AsyncUDP.h>

class NetbiosName {
public:
    // `name`: at most 15 characters; sent and matched in upper case.
    bool begin(const char* name);

private:
    void onPacket(AsyncUDPPacket& packet);
    AsyncUDP _udp;
    char _name[16] = "";
};
