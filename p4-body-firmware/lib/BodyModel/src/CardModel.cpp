#include "CardModel.h"

#include <cstring>

namespace body {

void CardModel::show(const char* id, uint32_t ttl_s, uint32_t now_ms)
{
    std::strncpy(_id, id ? id : "", kIdLen - 1);
    _id[kIdLen - 1] = '\0';
    _visible  = true;
    _shown_ms = now_ms;
    // ttl is capped at 3600 s by the protocol, so this cannot overflow.
    _ttl_ms = ttl_s * 1000u;
}

bool CardModel::clear(const char* id)
{
    if (!_visible) {
        return false;
    }
    if (id && id[0] != '\0' && std::strcmp(id, _id) != 0) {
        return false;  // a different card: leave this one alone
    }
    _visible = false;
    _id[0]   = '\0';
    return true;
}

bool CardModel::expire(uint32_t now_ms)
{
    if (!_visible || _ttl_ms == 0) {
        return false;
    }
    if (now_ms - _shown_ms < _ttl_ms) {  // unsigned: wrap-safe
        return false;
    }
    _visible = false;
    _id[0]   = '\0';
    return true;
}

}  // namespace body
