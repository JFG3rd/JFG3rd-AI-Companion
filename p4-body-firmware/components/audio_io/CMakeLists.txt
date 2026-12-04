idf_component_register(
    SRCS "src/audio_io.c"
    INCLUDE_DIRS "include"
    REQUIRES freertos esp_common driver log
    PRIV_REQUIRES esp32_p4_function_ev_board es8311 board_i2c
)
