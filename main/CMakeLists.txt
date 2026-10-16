
# Hal
file(GLOB_RECURSE HAL_SRCS
    hal/*.c
    hal/*.cpp
)
set(HAL_INCS
    hal/
)

# App
file(GLOB_RECURSE APP_SRCS
    apps/*.c
    apps/*.cpp
)
set(APP_INCS
    apps/
)



idf_component_register(SRCS "main.cpp" ${HAL_SRCS} ${APP_SRCS}
                    INCLUDE_DIRS "." ${HAL_INCS} ${APP_INCS}
                    REQUIRES
                    mqtt driver nvs_flash
                    vfs fatfs wear_levelling
                    lvgl LovyanGFX abobija-rc522 espressif__led_strip
                    esp_http_client esp_wifi esp_event esp_netif esp_timer
                    esp_adc mbedtls bt json)
