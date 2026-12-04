# Display bring-up (display_init.c) and the multi-touch indev (touch_gesture.c),
# from SpectraLab-P4's display_ui component; see components/README.md.
idf_component_register(
    SRCS
        "src/display_init.c"
        "src/touch_gesture.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        esp_lcd
        lvgl
        esp_lcd_touch
    PRIV_REQUIRES
        freertos
        log
        driver
        esp_hw_support
        esp32_p4_function_ev_board
        esp_lvgl_port
        esp_lcd_ek79007
        esp_lcd_touch_gt911
        board_i2c
)
