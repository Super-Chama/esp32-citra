idf_component_register(
    SRCS main.cpp ble.cpp st7789.cpp touch.cpp
    INCLUDE_DIRS "."
    PRIV_REQUIRES citra driver esp_driver_gpio esp_driver_spi esp_timer bt nvs_flash)
# NimBLE's tables are meant to be partly initialised.
set_source_files_properties(ble.cpp PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers")
