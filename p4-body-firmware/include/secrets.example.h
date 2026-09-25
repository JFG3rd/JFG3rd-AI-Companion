// Copy to include/secrets.h (gitignored) and fill in:
//   cp include/secrets.example.h include/secrets.h
//
// Optional. These are only the factory defaults: the Pi address can be set
// (and is then stored in NVS) from the device console at
// http://stackchan-body-xxxx.local/. Wi-Fi is NOT configured here: the body
// opens a setup access point on first boot (see README.md / UsersManual.md).
#pragma once

// Raspberry Pi running pi-companion (WebSocket server). An IP address is the
// most reliable choice; "" leaves it unset until it is entered in the console.
#define PI_HOST ""
#define PI_PORT 8765
