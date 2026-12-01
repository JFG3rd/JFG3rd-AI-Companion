// StatusLeds: what colour each keycap LED shows.
//
// A local reflex: it depends only on the link state and the privacy flag the
// body already has, never on a reply from the Pi. Colours are full-scale; the
// panel_button component scales them down to the configured brightness.
//
//   Pi connected: the Talk key (1) blue, the Privacy key (2) green, so you can tell them apart
//   amber  joining Wi-Fi, or Wi-Fi up and connecting to the Pi (both keys)
//   purple setup access point active (both keys)
//   dim white  no network at all (Wi-Fi could not start)
//   red    key 2 only, whenever privacy is on (overrides the status colour)
#pragma once

#include "BodyModel.h"

namespace body {

enum class LinkState : uint8_t { Offline, Joining, SetupAp, WifiUp, PiConnected };

struct LedColors {
    Rgb talk;     // key 1
    Rgb privacy;  // key 2
};

inline Rgb statusColor(LinkState s)
{
    switch (s) {
        case LinkState::PiConnected: return {0, 255, 0};
        case LinkState::Joining:
        case LinkState::WifiUp:      return {255, 140, 0};
        case LinkState::SetupAp:     return {160, 0, 255};
        case LinkState::Offline:
        default:                     return {60, 60, 60};
    }
}

inline LedColors ledColors(LinkState s, bool privacy)
{
    const Rgb status = statusColor(s);
    const Rgb talk   = s == LinkState::PiConnected ? Rgb{0, 80, 255} : status;  // blue: the Talk key
    return {talk, privacy ? Rgb{255, 0, 0} : status};
}

}  // namespace body
