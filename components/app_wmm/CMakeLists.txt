idf_component_register(SRCS "app_wmm.c" INCLUDE_DIRS "include")
target_link_libraries(${COMPONENT_LIB} PRIVATE m)
