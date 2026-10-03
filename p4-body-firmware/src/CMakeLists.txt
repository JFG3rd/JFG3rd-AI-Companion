# Main application component. PlatformIO adds the PlatformIO libraries
# (lib/BodyModel, ../shared/firmware Protocol + Timing, ArduinoJson) to this
# component's include path and link line.
idf_component_register(
    SRCS
        "main.cpp"
        "App.cpp"
        "PiLink.cpp"
        "BodyView.cpp"
        "CardView.cpp"
        "StatusOverlay.cpp"
        "RadarBridge.cpp"
        "AudioLink.cpp"
    INCLUDE_DIRS
        "."
        "../include"
    REQUIRES
        esp32_p4_function_ev_board
        esp_lvgl_port
        lvgl
        esp_websocket_client
        esp_wifi
        esp_netif
        esp_event
        esp_timer
        nvs_flash
        app_update
        heap
        esp_driver_uart
        lwip
        display_hw
        net_mgr
        panel_button
        settings_mgr
        web_server
        audio_io
)
