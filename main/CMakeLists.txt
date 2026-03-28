idf_component_register(SRCS "main.c" "audio_capture.c" "tempo_detector.c" "display.c"
                    INCLUDE_DIRS "."
                    REQUIRES driver esp_timer esp_driver_i2c esp_driver_i2s esp_driver_gpio esp_codec_dev
                    KCONFIG_PROJBUILD "${CMAKE_CURRENT_LIST_DIR}/Kconfig.projbuild")
