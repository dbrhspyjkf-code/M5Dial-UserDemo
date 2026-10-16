SET (RC522_REQUIRES
    esp_event
    driver # IDF 5.1: gpio + i2c + spi all live in `driver` (the
           # esp_driver_* split only exists from IDF 5.3+)
)

idf_component_register(
    # `internal` is also PUBLIC: rfid_service builds a custom driver
    # handle to reuse the shared I2C0 bus (already installed by HAL),
    # which needs rc522_driver_internal.h / rc522_types_internal.h
    INCLUDE_DIRS
        include
        internal
    PRIV_INCLUDE_DIRS
        internal
    SRCS
        src/rc522.c
        src/rc522_helpers.c
        src/rc522_pcd.c
        src/rc522_picc.c
        src/picc/rc522_mifare.c
        src/picc/rc522_nxp.c
        src/rc522_driver.c
        src/driver/rc522_spi.c
        src/driver/rc522_i2c.c
    REQUIRES
        ${RC522_REQUIRES}
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Werror # Warning as error
    #-pedantic
    -Wextra
    -Wall
    -Wshadow
    -Wcast-qual
    -Wswitch-default
    #-Wswitch-enum
    #-Wconversion
    -Wunreachable-code
    -Wuninitialized
    -Winit-self
    -Wpointer-arith
    -Werror-implicit-function-declaration
)
