idf_component_register(
    SRCS "main.cpp" "spp_link.cpp"
    INCLUDE_DIRS "."
    REQUIRES app_protocol sensors system_config bt shot_detector stasys_cmd stasys_cal stasys_analytics nvs_flash esp_timer
)
