idf_component_register(SRCS "app_locate.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES app_codec app_net esp_mosaico_app_recovery nvs_flash log)
