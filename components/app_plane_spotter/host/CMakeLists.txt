cmake_minimum_required(VERSION 3.20)
project(plane_spotter_backend LANGUAGES C)

if(NOT ESP_GSP_COMPONENT_DIR AND DEFINED ENV{ESP_GSP_COMPONENT_DIR})
    set(ESP_GSP_COMPONENT_DIR "$ENV{ESP_GSP_COMPONENT_DIR}")
endif()
if(NOT ESP_GSP_COMPONENT_DIR)
    foreach(candidate IN ITEMS
            "${CMAKE_CURRENT_LIST_DIR}/../../../managed_components/espressif__esp-gsp")
        get_filename_component(candidate "${candidate}" ABSOLUTE)
        if(EXISTS "${candidate}/tools/sim_bridge/CMakeLists.txt")
            set(ESP_GSP_COMPONENT_DIR "${candidate}")
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge/CMakeLists.txt")
    message(FATAL_ERROR
        "Install espressif/esp-gsp first, or set ESP_GSP_COMPONENT_DIR")
endif()

add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)
gsp_add_backend(plane_spotter_backend
    SOURCES ../app_plane_spotter.c ../ps_radar.c ../../app_geo/app_geo.c ../../app_wmm/app_wmm.c
        ../../app_traffic/app_traffic.c ../../app_traffic/traffic_sim.c
        ../../app_codec/app_codec.c ../../app_codec/codec_json.c ../../app_codec/codec_source.c platform_pc.c pc_live.c
    INCLUDE_DIRECTORIES ../include .. ../../app_geo/include ../../app_wmm/include ../../app_traffic/include ../../app_codec/include
    SCENES ../ui/main.json)
if(NOT MSVC)
    target_link_libraries(plane_spotter_backend PRIVATE m)
endif()
