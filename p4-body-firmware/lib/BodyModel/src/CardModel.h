// CardModel: lifetime of the info card on the body display.
//
// Only the bookkeeping (which card, until when); the title and text are held
// by CardView. Pure C++ for the native tests.
//
//   display_show  -> show(): replaces any card; ttl_s 0 = until cleared
//   display_clear -> clear(): an empty id clears any card, otherwise only the
//                    card with that id (clearing a card that is already gone
//                    is not an error)
#pragma once

#include <cstddef>
#include <cstdint>

namespace body {

class CardModel {
public:
    static constexpr size_t kIdLen = 24;  // = proto::kCardIdLen

    void show(const char* id, uint32_t ttl_s, uint32_t now_ms);
    // Returns true when a card was removed.
    bool clear(const char* id);
    // Call every tick; returns true exactly once, when the card's ttl runs out.
    bool expire(uint32_t now_ms);

    bool visible() const { return _visible; }
    const char* id() const { return _id; }

private:
    bool _visible     = false;
    char _id[kIdLen]  = "";
    uint32_t _shown_ms = 0;
    uint32_t _ttl_ms   = 0;  // 0 = no expiry
};

}  // namespace body
