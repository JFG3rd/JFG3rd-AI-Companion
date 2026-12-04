#include "NetbiosName.h"

#include <WiFi.h>

#include <cctype>
#include <cstring>

namespace {
constexpr uint16_t kPort = 137;

// A NetBIOS name in a query: 32 bytes, each half-byte + 'A', padded with spaces (16th byte: suffix).
bool decodeName(const uint8_t* p, char* out)
{
    for (int i = 0; i < 16; ++i) {
        const int hi = p[2 * i] - 'A', lo = p[2 * i + 1] - 'A';
        if (hi < 0 || hi > 15 || lo < 0 || lo > 15) return false;
        out[i] = static_cast<char>((hi << 4) | lo);
    }
    int n = 15;
    while (n > 0 && out[n - 1] == ' ') --n;
    out[n] = '\0';
    return true;
}
}  // namespace

bool NetbiosName::begin(const char* name)
{
    size_t i = 0;
    for (; name[i] && i < sizeof(_name) - 1; ++i) _name[i] = static_cast<char>(std::toupper(name[i]));
    _name[i] = '\0';
    _udp.onPacket([this](AsyncUDPPacket& packet) { onPacket(packet); });
    return _udp.listen(kPort);
}

void NetbiosName::onPacket(AsyncUDPPacket& packet)
{
    // Header (12) + name length (1) + encoded name (32) + 0 (1) + type (2) + class (2).
    const uint8_t* q = packet.data();
    if (packet.length() < 50 || (q[2] & 0x80) != 0 || q[12] != 32) return;  // a question, one name
    char asked[17];
    if (!decodeName(q + 13, asked) || std::strcmp(asked, _name) != 0) return;
    uint8_t a[62];
    std::memcpy(a, q, 2);                                  // the question's id
    a[2] = 0x85;                                           // a response, authoritative
    a[3] = 0x00;
    const uint8_t counts[8] = {0, 0, 0, 1, 0, 0, 0, 0};    // no questions, one answer
    std::memcpy(a + 4, counts, 8);
    std::memcpy(a + 12, q + 12, 34);                       // the name as asked (length, 32 bytes, 0)
    const uint8_t rest[16] = {0x00, 0x20, 0x00, 0x01,      // type NB, class IN
                              0x00, 0x04, 0x93, 0xE0,      // TTL 300000 s
                              0x00, 0x06, 0x00, 0x00};     // 6 bytes: flags, then the address
    std::memcpy(a + 46, rest, 12);
    // Our own address: a broadcast question's localIP() is the broadcast address.
    const uint32_t ip = static_cast<uint32_t>(WiFi.localIP());  // network order, as lwIP keeps it
    std::memcpy(a + 58, &ip, 4);
    _udp.writeTo(a, sizeof(a), packet.remoteIP(), packet.remotePort());
}
