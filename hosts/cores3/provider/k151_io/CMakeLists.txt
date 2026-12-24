idf_component_register(
  SRCS "install.c" "../../hal/bus.c" "../../gpio/pins.c"
  INCLUDE_DIRS "."
  PRIV_REQUIRES bsp quickjs-ng esp_driver_gpio esp_driver_uart esp_driver_ledc esp_lcd esp_rom log)
if(DEFINED ENV{CORES3_HIL_MAC})
  target_compile_definitions(${COMPONENT_LIB} PRIVATE K151_VOICE_HIL=1)
endif()
