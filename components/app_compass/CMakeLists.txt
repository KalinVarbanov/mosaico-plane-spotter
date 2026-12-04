idf_component_register(SRCS "app_compass.c"
    INCLUDE_DIRS "include"
    REQUIRES app_plane_spotter
    PRIV_REQUIRES app_heading esp-mosaico-bsp esp_timer nvs_flash log)
