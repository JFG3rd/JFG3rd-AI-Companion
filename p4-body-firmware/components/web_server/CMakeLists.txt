# Web assets live in ../../web/ and are baked into src/web_assets.c by
# tools/gen_web_assets.py, which PlatformIO runs before every build.
# (ESP-IDF's EMBED_TXTFILES is broken under PlatformIO's SCons wrapper.)
idf_component_register(
    SRCS
        "src/web_server.c"
        "src/web_assets.c"
        "src/log_ring.c"
        # The login tokens, shared with the head and the same as the Pi's (M1.4). Built here only:
        # nothing in src/ includes webauth.h, so PlatformIO does not build it a second time.
        "../../../shared/firmware/WebAuth/src/webauth.c"
        "../../../shared/firmware/WebAuth/src/webauth_httpd.c"
    INCLUDE_DIRS
        "include"
    PRIV_INCLUDE_DIRS
        "src"
        "../../../shared/firmware/WebAuth/src"
    REQUIRES
        esp_http_server
        esp_https_server
        settings_mgr
    PRIV_REQUIRES
        net_mgr
        log
        json
        esp_timer
        esp_system
        app_update
        freertos
        heap
        mbedtls
        esp_hw_support
)
