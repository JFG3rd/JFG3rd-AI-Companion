// Copy to include/secrets.h (gitignored) and fill in:
//   cp include/secrets.example.h include/secrets.h
#pragma once

#define WIFI_SSID "your-ssid"
#define WIFI_PASSWORD "your-password"

// Optional fixed address on WIFI_SSID, applied at every start. Leave WIFI_STATIC_IP
// empty ("") to keep what the Wi-Fi page set (DHCP by default).
// Pick an address outside the router's DHCP pool. WIFI_DNS empty = use the gateway.
#define WIFI_STATIC_IP ""
#define WIFI_GATEWAY   ""
#define WIFI_NETMASK   "255.255.255.0"
#define WIFI_DNS       ""

// More networks (optional), for a head that moves between places. They are added to
// the saved list (the end of it the first time); the order and anything else is
// chosen on the head's Wi-Fi page, http://<head>/wifi-setup.html. One line each:
//   {"SSID", "password"},
#define WIFI_NETWORKS \
    /* {"OtherWiFi", "other-password"}, */

// Fixed addresses per network (optional), applied at every start; the same format
// as the body display's secrets.h: {"SSID", "address", "gateway", "netmask", "DNS"},
// DNS "" = the gateway; address "" = DHCP.
#define WIFI_STATIC_IPS \
    /* {"OtherWiFi", "192.168.2.33", "192.168.2.1", "255.255.255.0", ""}, */

// Raspberry Pi running pi-companion (WebSocket server).
// An IP address is the most reliable choice; "<hostname>.local" also works if mDNS resolves.
#define PI_HOST "192.168.1.10"
#define PI_PORT 8765

// ArduinoOTA password. Leave empty ("") to disable OTA entirely.
#define OTA_PASSWORD "change-me"
