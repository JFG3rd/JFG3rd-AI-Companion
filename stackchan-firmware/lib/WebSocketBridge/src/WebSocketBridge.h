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

struct BridgeConfig {
    const char* wifi_ssid     = "";
    const char* wifi_password = "";
    // Fixed address on that network ("a.b.c.d"); an empty static_ip means DHCP.
    // dns may be empty (then the gateway is used).
    const char* static_ip     = "";
    const char* gateway       = "";
    const char* netmask       = "255.255.255.0";
    const char* dns           = "";
    const char* hostname      = "stackchan";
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

struct BridgeStatus {
    bool wifi_connected   = false;
    bool ws_connected     = false;
    char ip[16]           = "0.0.0.0";
    int32_t rssi          = 0;
    uint32_t ws_connects  = 0;
    uint32_t tx_dropped   = 0;
    uint32_t rx_dropped   = 0;
    uint32_t reconnect_interval_ms = 0;
    bool ota_enabled      = false;
    bool ota_active       = false;
    uint8_t ota_progress  = 0;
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

private:
    static void taskEntry(void* arg);
    void taskLoop();
    void applyStaticIp();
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

    bool _ws_started  = false;
    bool _ota_enabled = false;
    bool _ota_started = false;
    uint32_t _reconnect_ms = 0;
};
