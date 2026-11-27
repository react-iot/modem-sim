idf_component_register(
    SRCS "main.c" "link.c" "board.c" "control.c" "usb.c" "gnss.c" "../../core/src/modemsim.c"
    INCLUDE_DIRS "." "../../core/include"
    EMBED_TXTFILES "index.html"
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash esp_driver_uart esp_driver_gpio
                  esp_http_server esp_timer lwip json)
