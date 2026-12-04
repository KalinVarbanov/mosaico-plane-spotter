idf_component_register(SRCS "app_feed.c"
    INCLUDE_DIRS "include"
    REQUIRES app_plane_spotter
    PRIV_REQUIRES app_codec app_locate app_net app_traffic esp_timer freertos heap log)
