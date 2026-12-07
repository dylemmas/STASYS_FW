idf_component_register(
    SRCS "stasys_cal.cpp"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash sensors system_config
)
