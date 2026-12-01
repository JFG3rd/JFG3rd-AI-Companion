// Resolves credentials: include/secrets.h if present, otherwise the example
// placeholders so a fresh clone still compiles (it just cannot join Wi-Fi).
#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "include/secrets.h not found - using secrets.example.h placeholders (Wi-Fi will not connect)"
#include "secrets.example.h"
#endif

// Optional settings added later: an older secrets.h without them still builds (DHCP).
#ifndef WIFI_STATIC_IP
#define WIFI_STATIC_IP ""
#endif
#ifndef WIFI_GATEWAY
#define WIFI_GATEWAY ""
#endif
#ifndef WIFI_NETMASK
#define WIFI_NETMASK "255.255.255.0"
#endif
#ifndef WIFI_DNS
#define WIFI_DNS ""
#endif
#ifndef WIFI_NETWORKS
#define WIFI_NETWORKS  // an older secrets.h: only WIFI_SSID
#endif
#ifndef WIFI_STATIC_IPS
#define WIFI_STATIC_IPS  // an older secrets.h: only WIFI_STATIC_IP
#endif
