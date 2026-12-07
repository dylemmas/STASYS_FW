idf_component_register(
    SRCS "stasys_cmd.cpp"
    INCLUDE_DIRS "include"
    REQUIRES stasys_proto stasys_session shot_detector stasys_cal system_config esp_timer
)
