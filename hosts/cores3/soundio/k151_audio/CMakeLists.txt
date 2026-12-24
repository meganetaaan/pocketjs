idf_component_register(SRCS "audio.c" "codec.c" INCLUDE_DIRS "."
    PRIV_REQUIRES bsp quickjs-ng esp_driver_i2s esp_rom esp_timer freertos heap log soc
    REQUIRED_IDF_TARGETS esp32s3)
if(CONFIG_K151_FIXTURE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE K151_AUDIO_DEMO=1)
endif()
if(DEFINED ENV{CORES3_HIL_MAC})
  target_compile_definitions(${COMPONENT_LIB} PRIVATE K151_VOICE_HIL=1)
endif()
