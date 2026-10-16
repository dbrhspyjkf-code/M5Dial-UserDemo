/**
 * @file rfid_service.cpp
 */
#include "rfid_service.h"
#include "rfid_service_config.h"
#include "../ha_client/ha_client.h"

#include <rc522.h>
#include <picc/rc522_mifare.h>
#include <picc/rc522_nxp.h>
#include <rc522_types_internal.h>
#include <rc522_driver_internal.h>
#include <driver/i2c.h>
#include <cstdio>
#include <cstring>
#include <esp_log.h>

namespace RFID_SERVICE
{
    static const char* TAG = "rfid_service";

    /* ------------------------------------------------------------------ */
    /* Shared-bus I2C driver                                              */
    /* ------------------------------------------------------------------ */

    /* The HAL installs the legacy I2C driver on I2C_NUM_0 at boot (shared
       with the touch controller, RTC, ...). abobija/rc522's stock
       rc522_i2c_create() would call i2c_driver_install() on the same
       port again, so we build the driver handle by hand: install is a
       no-op, send/receive talk to 0x28 exactly like the stock one. */
    static esp_err_t _shared_i2c_install(const rc522_driver_handle_t driver)
    {
        (void)driver; /* bus already up - nothing to do */
        return ESP_OK;
    }

    static esp_err_t _shared_i2c_send(const rc522_driver_handle_t driver, uint8_t address, const rc522_bytes_t* bytes)
    {
        uint8_t buffer[65];
        buffer[0] = address;
        memcpy(buffer + 1, bytes->ptr, bytes->length);

        return i2c_master_write_to_device(I2C_NUM_0, 0x28, buffer, bytes->length + 1, pdMS_TO_TICKS(1000));
    }

    static esp_err_t _shared_i2c_receive(const rc522_driver_handle_t driver, uint8_t address, rc522_bytes_t* bytes)
    {
        (void)driver;
        return i2c_master_write_read_device(I2C_NUM_0, 0x28, &address, 1, bytes->ptr, bytes->length, pdMS_TO_TICKS(1000));
    }

    /* No RST GPIO wired to the RC522 on this board - tell the library
       to fall back to its soft-reset path. */
    static esp_err_t _shared_i2c_reset(const rc522_driver_handle_t driver)
    {
        (void)driver;
        return RC522_ERR_RST_PIN_UNUSED;
    }

    /* ------------------------------------------------------------------ */
    /* State                                                               */
    /* ------------------------------------------------------------------ */

    static HAL::HAL* s_hal = nullptr;
    static rc522_handle_t s_rc522 = nullptr;

    static uint64_t s_last_scanned_sn = 0;
    static char s_last_type_name[32] = { 0 };
    static char s_last_content[40] = { 0 };

    /* Write request / result, written by the scan-event task, read by
       the app task. Simple flag discipline is enough: request_write is
       only called from the app task while no tag event is processing
       our armed flag, and results are only cleared from the app task
       after reading them. */
    static volatile bool s_write_armed = false;
    static uint8_t s_write_payload[WRITE_PAYLOAD_SIZE] = { 0 };
    static volatile bool s_write_result_ready = false;
    static bool s_write_ok = false;
    static char s_write_line1[40] = { 0 };
    static char s_write_line2[40] = { 0 };

    /* ------------------------------------------------------------------ */
    /* Helpers                                                             */
    /* ------------------------------------------------------------------ */

    static void _turn_off_everything()
    {
        const struct { const char* domain; const char* entity; const char* name; } targets[] = {
            { "switch", RFID_SWITCH_1, "餐厅灯" },
            { "switch", RFID_SWITCH_2, "书台灯" },
            { "switch", RFID_SWITCH_3, "筒灯" },
            { "switch", RFID_SWITCH_4, "吸顶灯" },
            { "fan",    RFID_FAN_1,    "风扇" },
        };
        for (const auto& t : targets)
        {
            const bool ok = HA_CLIENT::call_service(RFID_HA_BASE_URL, RFID_HA_TOKEN, t.domain, "turn_off", t.entity);
            ESP_LOGI(TAG, "turn_off %s (%s): %s", t.name, t.entity, ok ? "ok" : "FAILED");
        }
    }

    static bool _is_phone_card(uint64_t sn)
    {
        if (sn == RFID_PHONE_CARD_SN)
            return true;
#if RFID_PHONE_CARD_SN_2 != 0
        if (sn == RFID_PHONE_CARD_SN_2)
            return true;
#endif
        return false;
    }

    /* Legacy SN packing (keeps configured phone-card SNs valid): the old
       driver packed the CL1 5-byte anticollision block (4 payload bytes
       + BCC) into a u64, MSB first. For 4-byte UIDs that is the UID+BCC;
       for 7/10-byte UIDs it was CT+UID[0..2]+BCC. Reproduce that. */
    static uint64_t _legacy_sn(const rc522_picc_uid_t* uid)
    {
        uint8_t b[4];
        if (uid->length <= 4)
        {
            memcpy(b, uid->value, uid->length);
            for (int i = uid->length; i < 4; i++) b[i] = 0;
        }
        else
        {
            b[0] = 0x88; /* cascade tag the old CL1 block started with */
            b[1] = uid->value[0];
            b[2] = uid->value[1];
            b[3] = uid->value[2];
        }
        const uint8_t bcc = b[0] ^ b[1] ^ b[2] ^ b[3];
        /* EXACT legacy packing (rc522_sn_to_u64): sn[4]<<32 | sn[3]<<24
           | sn[2]<<16 | sn[1]<<8 | sn[0] - BCC in the TOP byte, first UID
           byte in the LOWEST. An earlier version mirrored this order,
           which silently broke the configured phone-card SN match
           (tap-to-turn-off stopped firing). */
        return ((uint64_t)bcc << 32) | ((uint64_t)b[3] << 24) | ((uint64_t)b[2] << 16)
             | ((uint64_t)b[1] << 8) | (uint64_t)b[0];
    }

    /* Compact display names - the library's full names (e.g.
       "MIFARE Ultralight or NXP NTAG", "PICC compliant with ...")
       overflow the 240px round screen on the 16px font. */
    static const char* _short_type_name(rc522_picc_type_t type)
    {
        switch (type)
        {
            case RC522_PICC_TYPE_ISO_14443_4:     return "ISO14443-4";
            case RC522_PICC_TYPE_ISO_18092:       return "ISO18092";
            case RC522_PICC_TYPE_MIFARE_UL:       return "NTAG/Ultralight";
            case RC522_PICC_TYPE_MIFARE_UL_EV1_1: return "UL EV1 80B";
            case RC522_PICC_TYPE_MIFARE_UL_EV1_2: return "UL EV1 164B";
            case RC522_PICC_TYPE_MIFARE_UL_C:     return "Ultralight C";
            case RC522_PICC_TYPE_MIFARE_UL_NANO:  return "UL NANO";
            case RC522_PICC_TYPE_MIFARE_UL_AES:   return "UL AES";
            default:                              return rc522_picc_type_name(type);
        }
    }

    static void _sn_to_str(const rc522_picc_t* picc, char* out, size_t out_size)
    {
        snprintf(out, out_size, "SN: %llu", (unsigned long long)_legacy_sn(&picc->uid));
    }

    /* Refine the generic Ultralight/NTAG type via GET_VERSION so both
       the write gate-check and content reads work. Non-family types
       are left untouched. */
    static void _refine_type(rc522_handle_t rc522, rc522_picc_t* picc)
    {
        if (picc->type != RC522_PICC_TYPE_MIFARE_UL)
            return;

        rc522_picc_type_t refined = picc->type;
        if (rc522_nxp_get_type(rc522, picc, &refined) == ESP_OK)
        {
            picc->type = refined;
            ESP_LOGI(TAG, "refined type: %s", rc522_picc_type_name(picc->type));
        }
        else
        {
            ESP_LOGW(TAG, "GET_VERSION failed, keeping generic type");
        }
    }

    /* Read the card's user data at the same location WRITE uses and
       format it for display: printable ASCII -> text, all zeros ->
       Empty, otherwise -> hex of the first 8 bytes. */
    static void _read_card_content(rc522_handle_t rc522, rc522_picc_t* picc)
    {
        s_last_content[0] = '\0';

        uint8_t data[16];
        bool got = false;

        if (rc522_mifare_type_is_classic_compatible(picc->type))
        {
            const uint8_t block = 4;
            rc522_mifare_key_t key;
            memset(key.value, 0xFF, sizeof(key.value)); /* factory transport key A */

            if (rc522_mifare_auth(rc522, picc, block, &key) == ESP_OK)
            {
                got = (rc522_mifare_read(rc522, picc, block, data) == ESP_OK);
                rc522_mifare_deauth(rc522, picc);
            }
        }
        else if (picc->type >= RC522_PICC_TYPE_MIFARE_UL_ && picc->type <= RC522_PICC_TYPE_NTAG216)
        {
            const uint8_t start_page = rc522_nxp_get_user_mem_start(picc->type);
            if (start_page >= 4)
            {
                got = (rc522_nxp_read(rc522, picc, start_page, data) == ESP_OK);
            }
        }

        if (!got)
            return; /* phone HCE, DESFire, locked cards: no preview */

        bool all_zero = true;
        bool printable = true;
        for (int i = 0; i < 16; i++)
        {
            if (data[i] != 0x00)
                all_zero = false;
            if (data[i] != 0x00 && (data[i] < 0x20 || data[i] > 0x7E))
                printable = false;
        }

        if (all_zero)
        {
            snprintf(s_last_content, sizeof(s_last_content), "Empty");
        }
        else if (printable)
        {
            char text[17];
            int n = 0;
            for (int i = 0; i < 16 && data[i] != 0x00; i++)
                text[n++] = (char)data[i];
            text[n] = '\0';
            snprintf(s_last_content, sizeof(s_last_content), "%s", text);
        }
        else
        {
            snprintf(s_last_content, sizeof(s_last_content),
                     "%02X %02X %02X %02X %02X %02X..",
                     data[0], data[1], data[2], data[3], data[4], data[5]);
        }

        ESP_LOGI(TAG, "content: %s", s_last_content);
    }

    /* ------------------------------------------------------------------ */
    /* Card write (runs in the scan event task, PICC already selected)    */
    /* ------------------------------------------------------------------ */

    static void _do_card_write(rc522_handle_t rc522, rc522_picc_t* picc)
    {
        char sn_buf[32];
        _sn_to_str(picc, sn_buf, sizeof(sn_buf));

        ESP_LOGI(TAG, "write armed -> tag: type=%d (%s) %s",
                 (int)picc->type, rc522_picc_type_name(picc->type), sn_buf);

        bool ok = false;

        if (rc522_mifare_type_is_classic_compatible(picc->type))
        {
            const uint8_t block = 4; /* first data block of sector 1 */
            rc522_mifare_key_t key;
            memset(key.value, 0xFF, sizeof(key.value)); /* factory transport key A */

            if (rc522_mifare_auth(rc522, picc, block, &key) != ESP_OK)
            {
                snprintf(s_write_line1, sizeof(s_write_line1), "Auth failed (key A)");
                snprintf(s_write_line2, sizeof(s_write_line2), "Factory key only");
            }
            else
            {
                uint8_t readback[RC522_MIFARE_BLOCK_SIZE];
                if (rc522_mifare_write(rc522, picc, block, s_write_payload) != ESP_OK)
                {
                    snprintf(s_write_line1, sizeof(s_write_line1), "Write NAK");
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                }
                else if (rc522_mifare_read(rc522, picc, block, readback) == ESP_OK
                         && memcmp(readback, s_write_payload, WRITE_PAYLOAD_SIZE) == 0)
                {
                    ok = true;
                    snprintf(s_write_line1, sizeof(s_write_line1), "%s block %d",
                             picc->type == RC522_PICC_TYPE_MIFARE_4K ? "MIFARE 4K" : "MIFARE 1K", block);
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                }
                else
                {
                    snprintf(s_write_line1, sizeof(s_write_line1), "Verify failed");
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                }
                rc522_mifare_deauth(rc522, picc);
            }
        }
        else if (picc->type >= RC522_PICC_TYPE_MIFARE_UL_ && picc->type <= RC522_PICC_TYPE_NTAG216)
        {
            /* NTAG21x / Ultralight family (refined type): 4 user pages
               of payload, starting at the first user page (4 on all
               NTAG/Ultralight tags); zero means the type stayed generic
               - refuse rather than scribble over the UID area */
            const uint8_t start_page = rc522_nxp_get_user_mem_start(picc->type);
            uint8_t page[RC522_NXP_PAGE_SIZE];
            uint8_t readback[16];

            if (start_page < 4)
            {
                snprintf(s_write_line1, sizeof(s_write_line1), "Type undetermined");
                snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
            }
            else
            {
            ok = true;
            for (int p = 0; p < 4; p++)
            {
                memcpy(page, s_write_payload + p * RC522_NXP_PAGE_SIZE, RC522_NXP_PAGE_SIZE);
                if (rc522_nxp_write(rc522, picc, start_page + p, page) != ESP_OK)
                {
                    ok = false;
                    snprintf(s_write_line1, sizeof(s_write_line1), "Page write NAK");
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                    break;
                }
            }

            if (ok)
            {
                if (rc522_nxp_read(rc522, picc, start_page, readback) == ESP_OK
                    && memcmp(readback, s_write_payload, WRITE_PAYLOAD_SIZE) == 0)
                {
                    snprintf(s_write_line1, sizeof(s_write_line1), "%s pages %u-%u",
                             _short_type_name(picc->type), start_page, start_page + 3);
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                }
                else
                {
                    ok = false;
                    snprintf(s_write_line1, sizeof(s_write_line1), "Verify failed");
                    snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
                }
            }
            }
        }
        else
        {
            snprintf(s_write_line1, sizeof(s_write_line1), "Unsupported: %s",
                     _short_type_name(picc->type));
            snprintf(s_write_line2, sizeof(s_write_line2), "%s", sn_buf);
        }

        ESP_LOGI(TAG, "write %s: %s / %s", ok ? "ok" : "FAIL", s_write_line1, s_write_line2);

        s_write_ok = ok;
        s_write_result_ready = true;

        /* Result feedback: happy double-beep / low fail buzz */
        if (s_hal != nullptr)
        {
            if (ok)
            {
                s_hal->buzz.tone(4000, 80);
                vTaskDelay(pdMS_TO_TICKS(100));
                s_hal->buzz.tone(5000, 120);
            }
            else
            {
                s_hal->buzz.tone(2000, 250);
            }
        }
    }

    /* ------------------------------------------------------------------ */
    /* Scan event                                                          */
    /* ------------------------------------------------------------------ */

    static void _event_handler(void* arg, esp_event_base_t base, int32_t event_id, void* event_data)
    {
        if (event_id != RC522_EVENT_PICC_STATE_CHANGED)
            return;

        rc522_picc_state_changed_event_t* event = (rc522_picc_state_changed_event_t*)event_data;
        rc522_picc_t* picc = event->picc;

        if (picc->state != RC522_PICC_STATE_ACTIVE)
            return;

        s_last_scanned_sn = _legacy_sn(&picc->uid);
        _refine_type(s_rc522, picc);
        snprintf(s_last_type_name, sizeof(s_last_type_name), "%s", _short_type_name(picc->type));
        ESP_LOGI(TAG, "tag active: SN=%llu type=%d (%s)",
                 (unsigned long long)s_last_scanned_sn, (int)picc->type, s_last_type_name);
        _read_card_content(s_rc522, picc);

        if (s_hal != nullptr)
        {
            s_hal->buzz.tone(4000, 100);
        }

        if (s_write_armed)
        {
            s_write_armed = false;
            _do_card_write(s_rc522, picc);
        }
        else if (_is_phone_card(s_last_scanned_sn))
        {
            ESP_LOGI(TAG, "phone card matched -> turning off all");
            _turn_off_everything();
        }
    }

    /* ------------------------------------------------------------------ */
    /* Public API                                                          */
    /* ------------------------------------------------------------------ */

    void init(HAL::HAL* hal)
    {
        s_hal = hal;

        /* Custom driver handle reusing the HAL-installed I2C0 bus */
        static rc522_driver_handle_t s_driver = nullptr;
        static struct rc522_driver_handle driver = {
            .config = nullptr,
            .device = nullptr,
            .meta = nullptr,
            .install = _shared_i2c_install,
            .send = _shared_i2c_send,
            .receive = _shared_i2c_receive,
            .reset = _shared_i2c_reset,
            .uninstall = nullptr,
        };
        s_driver = &driver;

        rc522_config_t config = {};
        config.driver = s_driver;
        config.poll_interval_ms = 125;
        /* The event handler makes blocking HTTP calls to Home Assistant
           and runs the card-write flow - give it headroom */
        config.task_stack_size = 8 * 1024;

        ESP_ERROR_CHECK(rc522_create(&config, &s_rc522));
        ESP_ERROR_CHECK(rc522_register_events(s_rc522, RC522_EVENT_PICC_STATE_CHANGED, _event_handler, nullptr));
        ESP_ERROR_CHECK(rc522_start(s_rc522));
    }

    uint64_t last_scanned_sn()
    {
        return s_last_scanned_sn;
    }

    const char* last_scanned_type_name()
    {
        return s_last_type_name;
    }

    const char* last_scanned_content()
    {
        return s_last_content;
    }

    void request_write(const uint8_t payload[WRITE_PAYLOAD_SIZE])
    {
        memcpy(s_write_payload, payload, WRITE_PAYLOAD_SIZE);
        s_write_result_ready = false;
        s_write_armed = true;
        ESP_LOGI(TAG, "write armed");
    }

    void cancel_write_request()
    {
        s_write_armed = false;
    }

    bool write_result_ready()
    {
        return s_write_result_ready;
    }

    bool write_ok()
    {
        return s_write_ok;
    }

    const char* write_detail_line1()
    {
        return s_write_line1;
    }

    const char* write_detail_line2()
    {
        return s_write_line2;
    }

    void clear_write_result()
    {
        s_write_result_ready = false;
    }
}
