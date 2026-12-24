idf_component_register(SRCS "transport.c" "guest.c" "station.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES quickjs-ng esp_netif esp_wifi esp_event lwip mbedtls esp_timer freertos log)
if(DEFINED ENV{CORES3_HIL_MAC})
  target_compile_definitions(${COMPONENT_LIB} PRIVATE K151_VOICE_HIL=1)
endif()
