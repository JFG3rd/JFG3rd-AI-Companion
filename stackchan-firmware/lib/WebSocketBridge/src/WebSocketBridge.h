// WebSocketBridge: Wi-Fi + WebSocket client (+ ArduinoOTA) in a dedicated
// FreeRTOS task.
//
// Why a task: TCP connect / DNS / OTA can block for seconds inside the
// networking libraries. Running them on core 0 keeps the main loop (radar,
// motion, display on core 1) responsive even while the Pi is unreachable.
// The main loop talks to the task only through lock-free ring buffers and a
// mutex-protected status snapshot.
#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/ringbuf.h>

#include <atomic>
#include <mutex>

#include "WifiList.h"

class WifiStore;

struct BridgeConfig {
    // The saved networks (preferred order, fixed addresses): scanned, then the
    // ones in range are tried in that order, then the rest (WifiList::joinOrder).
    WifiStore* networks       = nullptr;
    const char* hostname      = "stackchan";
    const char* netbios_name  = nullptr;  // answered on the LAN (NetBIOS) once Wi-Fi is up; nullptr: none
    const char* host          = "";
    uint16_t port             = 8765;
    const char* path          = "/stackchan";
    uint32_t reconnect_min_ms = 500;
    uint32_t reconnect_max_ms = 10000;
    uint32_t heartbeat_interval_ms = 5000;
    uint32_t heartbeat_timeout_ms  = 3000;
    uint8_t heartbeat_failures     = 2;
    size_t tx_ring_bytes      = 8192;
    size_t rx_ring_bytes      = 8192;
    size_t max_message_bytes  = 1024;
    const char* ota_password  = "";  // empty disables OTA
    uint16_t ota_port         = 3232;
    int task_core             = 0;
    uint32_t task_stack       = 8192;
    uint32_t task_priority    = 3;
};

// What the last scan for the web page found (the network task runs it).
struct ScanResult {
    char ssid[wifi::kSsidMax] = "";
    int8_t rssi = 0;
};
constexpr size_t kScanMax = 20;

// Why the link to the Pi dropped (2026-12-07: it dropped ~16 times an hour while the camera streamed).
struct WsDrop {
    uint32_t at_ms         = 0;  // millis() of the drop
    uint32_t rx_age_ms     = 0;  // since the last thing heard from the Pi (a message, a pong, a ping)
    uint32_t free_internal = 0;  // internal RAM then
    uint32_t largest       = 0;  // its largest free block
    uint32_t send_fails    = 0;  // sends refused by the client during that session
};

struct BridgeStatus {
    bool wifi_connected   = false;
    char ssid[wifi::kSsidMax] = "";  // the network joined (or being tried)
    bool ws_connected     = false;
    char ip[16]           = "0.0.0.0";
    int32_t rssi          = 0;
    char bssid[18]        = "";  // the access point joined (a mesh has several with one name)
    uint8_t channel       = 0;
    char pinned_ap[18]    = "";  // setPinnedAp ("" = the strongest)
    uint32_t ws_connects  = 0;
    uint32_t tx_dropped   = 0;
    uint32_t rx_dropped   = 0;
    uint32_t reconnect_interval_ms = 0;
    uint32_t rejoins      = 0;  // self-repairs: Wi-Fi left and joined afresh (no Pi link for 5 min)
    bool ota_enabled      = false;
    bool ota_active       = false;
    uint8_t ota_progress  = 0;
    static constexpr int kDrops = 4;
    WsDrop drops[kDrops];   // the latest first
    uint32_t drop_count   = 0;
};

class WebSocketBridge {
public:
    bool begin(const BridgeConfig& cfg);

    // --- called from the main loop ---
    // Queue a text message. Returns false (and counts a drop) when not
    // connected or the TX ring is full. Never blocks.
    bool send(const char* data, size_t len);
    // Pop one received message into `out` (NUL-terminated). Never blocks.
    bool receive(char* out, size_t cap, size_t& len);
    BridgeStatus status() const;
    // One-shot edge events for the main loop.
    bool takeConnectedEvent() { return _evt_connected.exchange(false); }
    bool takeDisconnectedEvent() { return _evt_disconnected.exchange(false); }
    // The web page's network list: start a scan (runs in the network task while
    // connected), then read what it found. scanning = still running.
    void requestScan() { _scan_wanted = true; }
    size_t scanResults(ScanResult* out, size_t max, bool& scanning) const;
    // M1.4: the robot CA, the head's certificate and key (PEM). With them the link is wss:// to
    // port + 1 (the Pi's TLS port; its certificate checked against the CA, ours as the client
    // certificate); without (nullptr or ""), plain ws:// to port, which the Pi takes for pairing only.
    // Reconnects. Copied.
    void setCredentials(const char* ca_pem, const char* cert_pem, const char* key_pem);
    bool secure() const { return _secure.load(); }
    static constexpr size_t kPemMax = 1600;

    // The pinned access point (2026-12-07; the user: the head belongs on the FRITZ!Repeater 6000): a BSSID
    // "AA:BB:CC:DD:EE:FF", or "" for the strongest. Saved (NVS "net"/"ap_pin"). Joining takes it when the scan
    // sees it, else the strongest; on another access point the head looks for it every 10 minutes and goes
    // back. A change moves the head at once. False: not a BSSID.
    bool setPinnedAp(const char* bssid);
    void pinnedAp(char* out, size_t cap) const;

private:
    static void taskEntry(void* arg);
    void taskLoop();
    void joinStep(uint32_t now);
    void startTry(uint32_t now);
    void pageScanStep();
    void pinStep(uint32_t now);
    void applyAddress(const wifi::Network& n);
    void onWsEvent(int type, uint8_t* payload, size_t length);
    void startOta();
    void drainTx();
    void flushTx();

    BridgeConfig _cfg;
    RingbufHandle_t _tx = nullptr;
    RingbufHandle_t _rx = nullptr;
    TaskHandle_t _task  = nullptr;

    mutable std::mutex _mutex;
    BridgeStatus _status;

    std::atomic<bool> _ws_connected{false};
    std::atomic<bool> _evt_connected{false};
    std::atomic<bool> _evt_disconnected{false};
    std::atomic<uint32_t> _tx_dropped{0};
    std::atomic<uint32_t> _rx_dropped{0};
    std::atomic<uint32_t> _last_rx_ms{0};
    std::atomic<uint32_t> _send_fails{0};

    bool _ws_started  = false;
    uint32_t _ws_events = 0;  // onWsEvent calls (the network task's own)
    std::atomic<bool> _secure{false};
    std::atomic<bool> _creds_changed{false};
    // In PSRAM (allocated in begin(); internal RAM is scarce): the pending ones guarded by _mutex,
    // the active ones the network task's (the client keeps pointers into them). kPemMax each.
    char* _pending_ca   = nullptr;
    char* _pending_cert = nullptr;
    char* _pending_key  = nullptr;
    char* _active_ca    = nullptr;
    char* _active_cert  = nullptr;
    char* _active_key   = nullptr;
    bool _ota_enabled = false;
    bool _ota_started = false;
    uint32_t _reconnect_ms = 0;

    // Joining (network task only).
    enum class Join : uint8_t { Scan, Scanning, Try, Wait, Joined };
    Join _join = Join::Scan;
    wifi::WifiList _list;      // snapshot for this pass
    wifi::JoinOrder _order;
    size_t _order_pos   = 0;
    uint32_t _since     = 0;   // when the current step started
    uint32_t _wait_ms   = 0;

    // The pinned access point (under _mutex; loaded in begin()).
    char _pin[18] = "";
    std::atomic<bool> _pin_changed{false};
    uint8_t _pin_bssid[6] = {};   // where the last join scan saw it (network task)
    int32_t _pin_channel  = 0;    // 0: not seen in the last scan
    char _pin_ssid[33]    = "";   // its network name
    bool _pin_scanning    = false;  // a scan for it while on another access point
    uint32_t _pin_check_at = 0;

    // The web page's scan.
    std::atomic<bool> _scan_wanted{false};
    bool _page_scanning = false;
    ScanResult _scan[kScanMax];
    size_t _scan_count  = 0;
    std::atomic<bool> _scan_busy{false};
};
