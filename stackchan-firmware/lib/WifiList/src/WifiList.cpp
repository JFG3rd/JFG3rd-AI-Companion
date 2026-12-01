#include "WifiList.h"

#include <cstdio>
#include <cstring>

namespace wifi {

namespace {
void copy(char* dst, size_t cap, const char* src)
{
    std::snprintf(dst, cap, "%s", src ? src : "");
}
}  // namespace

bool parseIp(const char* text, uint32_t& out)
{
    unsigned a, b, c, d;
    char extra;
    if (text == nullptr || std::sscanf(text, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 ||
        b > 255 || c > 255 || d > 255) {
        return false;
    }
    out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

void formatIp(uint32_t ip, char* out, size_t cap)
{
    if (ip == 0) {
        copy(out, cap, "");
        return;
    }
    std::snprintf(out, cap, "%u.%u.%u.%u", static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 255),
                  static_cast<unsigned>((ip >> 8) & 255), static_cast<unsigned>(ip & 255));
}

int WifiList::find(const char* ssid) const
{
    if (ssid == nullptr) return -1;
    for (size_t i = 0; i < _count; ++i) {
        if (std::strncmp(_nets[i].ssid, ssid, kSsidMax) == 0) return static_cast<int>(i);
    }
    return -1;
}

bool WifiList::add(const char* ssid, const char* pass, bool front)
{
    if (ssid == nullptr || ssid[0] == '\0' || std::strlen(ssid) >= kSsidMax ||
        (pass != nullptr && std::strlen(pass) >= kPassMax)) {
        return false;
    }
    const int found = find(ssid);
    if (found >= 0) {
        copy(_nets[found].pass, kPassMax, pass);
        if (front) move(ssid, 0);
        return true;
    }
    Network n;
    copy(n.ssid, kSsidMax, ssid);
    copy(n.pass, kPassMax, pass);
    if (_count == kMaxNetworks) {
        --_count;  // the last (least preferred) one makes room
    }
    if (front) {
        for (size_t i = _count; i > 0; --i) _nets[i] = _nets[i - 1];
        _nets[0] = n;
    } else {
        _nets[_count] = n;
    }
    ++_count;
    return true;
}

bool WifiList::forget(const char* ssid)
{
    const int found = find(ssid);
    if (found < 0) return false;
    for (size_t i = static_cast<size_t>(found); i + 1 < _count; ++i) _nets[i] = _nets[i + 1];
    --_count;
    _nets[_count] = Network{};
    return true;
}

bool WifiList::move(const char* ssid, size_t to_index)
{
    const int found = find(ssid);
    if (found < 0) return false;
    const size_t from = static_cast<size_t>(found);
    if (to_index >= _count) to_index = _count - 1;
    const Network moving = _nets[from];
    if (from < to_index) {
        for (size_t i = from; i < to_index; ++i) _nets[i] = _nets[i + 1];
    } else {
        for (size_t i = from; i > to_index; --i) _nets[i] = _nets[i - 1];
    }
    _nets[to_index] = moving;
    return true;
}

bool WifiList::setIp(const char* ssid, const IpConfig& ip)
{
    const int found = find(ssid);
    if (found < 0 || (ip.use_static && (ip.ip == 0 || ip.netmask == 0))) return false;
    _nets[found].ip = ip;
    return true;
}

JoinOrder WifiList::joinOrder(const char* const* scan_ssids, size_t scan_count) const
{
    JoinOrder order;
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < _count; ++i) {
            bool seen = false;
            for (size_t s = 0; s < scan_count && !seen; ++s) {
                seen = scan_ssids[s] != nullptr && std::strncmp(scan_ssids[s], _nets[i].ssid, kSsidMax) == 0;
            }
            if (seen != (pass == 0)) continue;
            order.index[order.count] = static_cast<uint8_t>(i);
            order.seen[order.count]  = seen;
            ++order.count;
        }
    }
    return order;
}

void WifiList::save(Blob& out) const
{
    out         = Blob{};
    out.count   = static_cast<uint8_t>(_count);
    for (size_t i = 0; i < _count; ++i) out.nets[i] = _nets[i];
}

bool WifiList::load(const Blob& in)
{
    if (in.version != kBlobVersion || in.count > kMaxNetworks) return false;
    *this  = WifiList{};
    _count = in.count;
    for (size_t i = 0; i < _count; ++i) {
        _nets[i] = in.nets[i];
        _nets[i].ssid[kSsidMax - 1] = '\0';  // whatever was stored, strings end here
        _nets[i].pass[kPassMax - 1] = '\0';
    }
    return true;
}

}  // namespace wifi
