// WifiStore: the head's saved Wi-Fi networks (WifiList) in NVS ("wifi"/"known"),
// shared by the network task (joins, core 0) and the web page (edits, core 1)
// under one mutex. Every change is saved at once.
#pragma once

#include <mutex>

#include "WifiList.h"

class WifiStore {
public:
    // Loads the saved list. secrets.h seeds it (see seed()); after that the web page edits it.
    void begin();
    // A network from secrets.h: appended if new (a known one keeps its place), password updated.
    void seed(const char* ssid, const char* pass);
    // A fixed address from secrets.h for a saved network, applied at every start.
    void preset(const char* ssid, const wifi::IpConfig& ip);

    wifi::WifiList snapshot() const;
    bool add(const char* ssid, const char* pass);  // from the web page: to the top
    bool forget(const char* ssid);
    bool move(const char* ssid, size_t to_index);
    bool setIp(const char* ssid, const wifi::IpConfig& ip);

private:
    void saveLocked();

    mutable std::mutex _mutex;
    wifi::WifiList _list;
};
