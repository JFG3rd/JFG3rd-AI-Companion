#pragma once

#include "WebSocketBridge.h"

class WebPortal {
public:
    void begin(const char* device_id, const char* firmware);
    void tick(const WebSocketBridge& bridge);

private:
    void startServer();

    const char* _device_id = "stackchan";
    const char* _firmware = "unknown";
    bool _started = false;
};