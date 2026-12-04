idf_component_register(SRCS "main.c"
    PRIV_REQUIRES app_compass app_display app_feed app_plane_spotter esp_iris esp_mosaico_app_recovery
        esp_mosaico_gsp_bundle esp_mosaico_gsp_iris esp_app_format nvs_flash log)
