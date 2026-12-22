idf_component_register(SRCS "app_main.c" "hue.c" "color.c" "bridge.c" "ui.c"
    EMBED_TXTFILES "hue_roots.pem"
    INCLUDE_DIRS "."
    PRIV_REQUIRES kode kscreen esp_http_client espressif__cjson nvs_flash espressif__mdns)
