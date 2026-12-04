idf_component_register(SRCS "app_plane_spotter.c" "ps_radar.c"
    INCLUDE_DIRS "include"
    REQUIRES esp-gsp app_traffic
    PRIV_REQUIRES app_geo app_wmm)
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_bundle.cmake")
mosaico_gsp_add_ui_bundle(${COMPONENT_LIB} "ui/main.json")
