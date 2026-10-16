/**
 * @file rfid_service.h
 * @brief Boot-time singleton that owns the RC522 scanner for the whole
 * device's lifetime (not tied to any app's onCreate/onDestroy).
 *
 * Two card actions ride on the same scan event loop:
 *  1. Phone-card tap -> Home Assistant turn-off (regardless of which
 *     app, if any, is open).
 *  2. On-demand card write, armed by app_rfid_test's WRITE page via
 *     request_write() - executed inside the scan event handler, where
 *     the PICC is already selected (MIFARE auth / NTAG page write).
 *
 * Backed by the abobija/rc522 component v3.5.2 (components/abobija-rc522)
 * with a custom driver handle that reuses the shared I2C0 bus the HAL
 * installed at boot (no second i2c_driver_install on the same port).
 */
#pragma once
#include <cstdint>
#include <rc522.h>
#include "../../../hal/hal.h"

namespace RFID_SERVICE
{
    constexpr int WRITE_PAYLOAD_SIZE = 16;

    /**
     * @brief Create and start the RC522 scanner, register the scan event
     * handler. Call exactly once, at boot, before the launcher starts.
     */
    void init(HAL::HAL* hal);

    /**
     * @brief The most recently scanned card's serial number this boot,
     * or 0 if nothing has been scanned yet. Same packing as the old
     * driver (CL1 5-byte block incl. BCC) so configured phone-card SNs
     * keep matching.
     */
    uint64_t last_scanned_sn();

    /**
     * @brief Card type name of the most recent scan (e.g. "NTAG215",
     * "MIFARE 1KB", "PICC compliant with ISO/IEC 14443-4"), or ""
     * when nothing was scanned. NTAG family types are refined via
     * GET_VERSION during the scan event.
     */
    const char* last_scanned_type_name();

    /**
     * @brief Formatted preview of the most recent card's user data
     * (same location WRITE uses: MIFARE block 4 / NTAG pages 4-7).
     * Printable ASCII is shown as text, zeros as "Empty", anything
     * else as hex; "" when nothing was scanned or the type does not
     * expose readable data (phone HCE etc.).
     */
    const char* last_scanned_content();

    /**
     * @brief Arm a card write: the next tag that enters the field gets
     * the payload written (MIFARE Classic -> block 4 with transport
     * key A; NTAG/Ultralight -> user pages), then read-back verified.
     * The result lands in the write_* getters; armed state clears.
     */
    void request_write(const uint8_t payload[WRITE_PAYLOAD_SIZE]);

    /**
     * @brief Disarm a pending write (e.g. leaving the WRITE page).
     */
    void cancel_write_request();

    /**
     * @brief True once the armed write finished (success or failure).
     * clear_write_result() resets it.
     */
    bool write_result_ready();

    bool write_ok();                     /* last write verified */
    const char* write_detail_line1();    /* e.g. "MIFARE 1K block 4" or failure reason */
    const char* write_detail_line2();    /* e.g. "SN: 1234..." */

    void clear_write_result();
}
