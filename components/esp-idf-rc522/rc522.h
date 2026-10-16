#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <esp_event.h>
#include <driver/spi_master.h>
#include <driver/i2c.h>

#define RC522_I2C_ADDRESS (0x28)

#define RC522_DEFAULT_SCAN_INTERVAL_MS (125)
#define RC522_DEFAULT_TASK_STACK_SIZE (4 * 1024)
#define RC522_DEFAULT_TASK_STACK_PRIORITY (4)
#define RC522_DEFAULT_SPI_CLOCK_SPEED_HZ (5000000)
#define RC522_DEFAULT_I2C_RW_TIMEOUT_MS (1000)
#define RC522_DEFAULT_I2C_CLOCK_SPEED_HZ (100000)

ESP_EVENT_DECLARE_BASE(RC522_EVENTS);

typedef struct rc522* rc522_handle_t;

typedef enum {
    RC522_TRANSPORT_SPI,
    RC522_TRANSPORT_I2C,
} rc522_transport_t;

typedef struct {
    uint16_t scan_interval_ms;         /*<! How fast will ESP32 scan for nearby tags, in miliseconds */
    size_t task_stack_size;            /*<! Stack size of rc522 task */
    uint8_t task_priority;             /*<! Priority of rc522 task */
    rc522_transport_t transport;       /*<! Transport that will be used. Defaults to SPI */
    union {
        struct {
            spi_host_device_t host;
            int miso_gpio;
            int mosi_gpio;
            int sck_gpio;
            int sda_gpio;
            int clock_speed_hz;
            uint32_t device_flags;     /*<! Bitwise OR of SPI_DEVICE_* flags */
            /**
             * @brief Set to true if the bus is already initialized. 
             *        NOTE: This property will be removed in future,
             *        once when https://github.com/espressif/esp-idf/issues/8745 is resolved
             * 
             */
            bool bus_is_initialized;
        } spi;
        struct {
            i2c_port_t port;
            int sda_gpio;
            int scl_gpio;
            int rw_timeout_ms;
            uint32_t clock_speed_hz;
        } i2c;
    };
} rc522_config_t;

typedef enum {
    RC522_EVENT_ANY = ESP_EVENT_ANY_ID,
    RC522_EVENT_NONE,
    RC522_EVENT_TAG_SCANNED,             /*<! Tag scanned */
} rc522_event_t;

typedef struct {
    rc522_handle_t rc522;
    void* ptr;
} rc522_event_data_t;

typedef struct {
    uint64_t serial_number;
} rc522_tag_t;

/* Tag info filled by rc522_tag_probe(). The SAK byte tells the tag
   family apart: 0x08 = MIFARE Classic 1K, 0x18 = MIFARE Classic 4K,
   0x00 = NTAG21x / MIFARE Ultralight family. */
typedef struct {
    uint8_t uid[10];         /* full UID, 4/7/10 bytes depending on the tag */
    uint8_t uid_len;         /* 4 (single), 7 (double, e.g. NTAG213), or 10 (triple) */
    uint8_t sak;             /* final SAK byte from the last SELECT response */
    uint64_t serial_number;  /* legacy CL1 5-byte packing, matches the scan-event SN */
} rc522_tag_info_t;

/**
 * @brief Create RC522 scanner handle.
 *        To start scanning tags call the rc522_start function.
 * @param config Configuration
 * @param out_rc522 Pointer to resulting new handle
 * @return ESP_OK on success
 */
esp_err_t rc522_create(rc522_config_t* config, rc522_handle_t* out_rc522);

esp_err_t rc522_register_events(rc522_handle_t rc522, rc522_event_t event, esp_event_handler_t event_handler, void* event_handler_arg);

esp_err_t rc522_unregister_events(rc522_handle_t rc522, rc522_event_t event, esp_event_handler_t event_handler);

/**
 * @brief Start to scan tags. If already started, ESP_OK will just be returned. Initialization function had to be
 *        called before this one.
 * @param rc522 Handle
 * @return ESP_OK on success
 */
esp_err_t rc522_start(rc522_handle_t rc522);

/**
 * @brief Start to scan tags. If already started, ESP_OK will just be returned.
 * @param rc522 Handle
 * @return ESP_OK on success
 */
#define rc522_resume(rc522) rc522_start(rc522)

/**
 * @brief Pause scan tags. If already paused, ESP_OK will just be returned.
 * @param rc522 Handle
 * @return ESP_OK on success
 */
esp_err_t rc522_pause(rc522_handle_t rc522);

/**
 * @brief One-shot tag detection: WUPA -> anticollision -> SELECT.
 *        Leaves the tag SELECTED (not halted), ready for the mfc_/ntag_
 *        commands below. Call only while scanning is paused - the scan
 *        task and manual tag commands must not drive the RC522 at the
 *        same time.
 * @param rc522 Handle
 * @param out_tag Filled with UID/SAK/serial number of the detected tag
 * @return ESP_OK on success, ESP_ERR_NOT_FOUND when no tag answers
 */
esp_err_t rc522_tag_probe(rc522_handle_t rc522, rc522_tag_info_t* out_tag);

/**
 * @brief MIFARE Classic: authenticate a block with key A or B.
 *        Tag must be selected (rc522_tag_probe) first.
 * @return ESP_OK on success, ESP_FAIL on auth error (wrong key / lost tag)
 */
esp_err_t rc522_mfc_auth(rc522_handle_t rc522, const rc522_tag_info_t* tag, uint8_t block_addr, const uint8_t key[6], bool use_key_b);

/**
 * @brief MIFARE Classic: write one 16-byte block (needs prior auth).
 * @return ESP_OK on success
 */
esp_err_t rc522_mfc_write_block(rc522_handle_t rc522, uint8_t block_addr, const uint8_t data[16]);

/**
 * @brief MIFARE Classic: read one 16-byte block (needs prior auth).
 * @return ESP_OK on success
 */
esp_err_t rc522_mfc_read_block(rc522_handle_t rc522, uint8_t block_addr, uint8_t out_data[16]);

/**
 * @brief NTAG21x / MIFARE Ultralight: write one 4-byte page (no auth
 *        needed on factory-fresh tags). Tag must be selected first.
 * @return ESP_OK on success
 */
esp_err_t rc522_ntag_write_page(rc522_handle_t rc522, uint8_t page_addr, const uint8_t data[4]);

/**
 * @brief NTAG21x / MIFARE Ultralight: read 16 bytes (4 pages) starting
 *        at start_page.
 * @return ESP_OK on success
 */
esp_err_t rc522_ntag_read(rc522_handle_t rc522, uint8_t start_page, uint8_t out_data[16]);

/**
 * @brief Destroy RC522 and free all resources. Cannot be called from event handler.
 * @param rc522 Handle
 */
void rc522_destroy(rc522_handle_t rc522);

#ifdef __cplusplus
}
#endif
