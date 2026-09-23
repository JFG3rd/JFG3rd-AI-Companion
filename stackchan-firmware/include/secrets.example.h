// Copy to include/secrets.h (gitignored) and fill in:
//   cp include/secrets.example.h include/secrets.h
#pragma once

#define WIFI_SSID "your-ssid"
#define WIFI_PASSWORD "your-password"

// Raspberry Pi running pi-companion (WebSocket server).
// An IP address is the most reliable choice; "<hostname>.local" also works if mDNS resolves.
#define PI_HOST "192.168.1.10"
#define PI_PORT 8765

// ArduinoOTA password. Leave empty ("") to disable OTA entirely.
#define OTA_PASSWORD "change-me"
