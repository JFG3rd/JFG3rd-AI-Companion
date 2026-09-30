// Copy to include/secrets.h (gitignored) and fill in:
//   cp include/secrets.example.h include/secrets.h
#pragma once

#define WIFI_SSID "your-ssid"
#define WIFI_PASSWORD "your-password"

// Optional fixed address on that network. Leave WIFI_STATIC_IP empty ("") for DHCP.
// Pick an address outside the router's DHCP pool. WIFI_DNS empty = use the gateway.
#define WIFI_STATIC_IP ""
#define WIFI_GATEWAY   ""
#define WIFI_NETMASK   "255.255.255.0"
#define WIFI_DNS       ""

// Raspberry Pi running pi-companion (WebSocket server).
// An IP address is the most reliable choice; "<hostname>.local" also works if mDNS resolves.
#define PI_HOST "192.168.1.10"
#define PI_PORT 8765

// ArduinoOTA password. Leave empty ("") to disable OTA entirely.
#define OTA_PASSWORD "change-me"
