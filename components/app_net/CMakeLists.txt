idf_component_register(SRCS "app_net.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES app_config esp_wifi esp_netif esp_event esp_http_client esp_timer mbedtls freertos log)
