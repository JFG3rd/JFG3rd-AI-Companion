#include "WifiStore.h"

#include <Preferences.h>
#include <esp_log.h>

#include <cstring>

namespace {
const char* TAG        = "WifiStore";
constexpr char kNs[]   = "wifi";
constexpr char kKey[]  = "known";
}  // namespace

void WifiStore::begin()
{
    std::lock_guard<std::mutex> lock(_mutex);
    Preferences prefs;
    if (!prefs.begin(kNs, true)) {
        ESP_LOGI(TAG, "no saved networks yet");
        return;
    }
    static wifi::WifiList::Blob blob;  // ~1 KB: kept off the caller's stack
    const size_t got = prefs.getBytes(kKey, &blob, sizeof(blob));
    prefs.end();
    if (got != sizeof(blob) || !_list.load(blob)) {
        ESP_LOGW(TAG, "saved networks unreadable (%u bytes): starting from secrets.h", static_cast<unsigned>(got));
        _list = wifi::WifiList{};
        return;
    }
    for (size_t i = 0; i < _list.count(); ++i) {
        ESP_LOGI(TAG, "saved[%u]: '%s'%s", static_cast<unsigned>(i), _list.at(i).ssid,
                 _list.at(i).ip.use_static ? " (fixed address)" : "");
    }
}

void WifiStore::seed(const char* ssid, const char* pass)
{
    if (ssid == nullptr || ssid[0] == '\0') return;
    std::lock_guard<std::mutex> lock(_mutex);
    const int found = _list.find(ssid);
    if (found >= 0 && std::strcmp(_list.at(found).pass, pass ? pass : "") == 0) return;  // nothing new
    if (_list.add(ssid, pass, false)) {
        saveLocked();
        ESP_LOGI(TAG, "'%s' from secrets.h %s", ssid, found >= 0 ? "updated" : "added");
    }
}

void WifiStore::preset(const char* ssid, const wifi::IpConfig& ip)
{
    std::lock_guard<std::mutex> lock(_mutex);
    const int found = _list.find(ssid);
    if (found < 0) {
        ESP_LOGW(TAG, "secrets.h addressing for '%s' ignored: not a saved network", ssid);
        return;
    }
    const wifi::IpConfig& had = _list.at(found).ip;
    if (had.use_static == ip.use_static &&
        (!ip.use_static || (had.ip == ip.ip && had.netmask == ip.netmask && had.gateway == ip.gateway &&
                            had.dns == ip.dns))) {
        return;
    }
    if (_list.setIp(ssid, ip)) {
        saveLocked();
        ESP_LOGI(TAG, "'%s' addressing set to %s from secrets.h", ssid, ip.use_static ? "fixed" : "DHCP");
    }
}

wifi::WifiList WifiStore::snapshot() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    return _list;
}

bool WifiStore::add(const char* ssid, const char* pass)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_list.add(ssid, pass, true)) return false;
    saveLocked();
    ESP_LOGI(TAG, "'%s' saved as the preferred network", ssid);
    return true;
}

bool WifiStore::forget(const char* ssid)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_list.forget(ssid)) return false;
    saveLocked();
    ESP_LOGI(TAG, "'%s' forgotten", ssid);
    return true;
}

bool WifiStore::move(const char* ssid, size_t to_index)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_list.move(ssid, to_index)) return false;
    saveLocked();
    ESP_LOGI(TAG, "'%s' moved to place %u", ssid, static_cast<unsigned>(to_index + 1));
    return true;
}

bool WifiStore::setIp(const char* ssid, const wifi::IpConfig& ip)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_list.setIp(ssid, ip)) return false;
    saveLocked();
    ESP_LOGI(TAG, "'%s' addressing set to %s", ssid, ip.use_static ? "fixed" : "DHCP");
    return true;
}

void WifiStore::saveLocked()
{
    static wifi::WifiList::Blob blob;
    _list.save(blob);
    Preferences prefs;
    if (!prefs.begin(kNs, false)) {
        ESP_LOGE(TAG, "NVS not available: networks not saved");
        return;
    }
    if (prefs.putBytes(kKey, &blob, sizeof(blob)) != sizeof(blob)) {
        ESP_LOGE(TAG, "saving the networks failed");
    }
    prefs.end();
}
