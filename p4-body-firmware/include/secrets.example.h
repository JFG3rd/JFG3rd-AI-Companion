// Copy to include/secrets.h (gitignored) and fill in:
//   cp include/secrets.example.h include/secrets.h
//
// Optional. The Pi address here is only the factory default: it can be set
// (and is then stored in NVS) from the device console at
// http://stackchan-body-xxxx.local/. Wi-Fi networks are NOT configured here:
// the body opens a setup access point on first boot (see README.md /
// UsersManual.md). Their fixed addresses can be (WIFI_STATIC_IPS below).
#pragma once

// Raspberry Pi running pi-companion (WebSocket server). An IP address is the
// most reliable choice; "" leaves it unset until it is entered in the console.
#define PI_HOST ""
#define PI_PORT 8765

// Password for firmware uploads over Wi-Fi (the body's page, tools/body_ota.sh).
// "" turns the upload off. Use a long random one.
#define OTA_PASSWORD ""

// Fixed addresses per Wi-Fi network, applied at every boot before the body joins. The
// network itself must already be saved on the body (setup portal); its password is not
// set here. Listed networks override what was set on the body's Wi-Fi page; others keep
// theirs. One line per network, each ending in a comma:
//   {"SSID", "address", "gateway", "netmask", "DNS"},   DNS "" = the gateway; address "" = DHCP
// Nothing listed = every network keeps its own addressing.
#define WIFI_STATIC_IPS \
    /* {"HomeWiFi", "192.168.1.34", "192.168.1.1", "255.255.255.0", "192.168.1.1"}, */
