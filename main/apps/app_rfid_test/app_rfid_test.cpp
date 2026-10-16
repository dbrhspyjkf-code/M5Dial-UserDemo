/**
 * @file app_rfid_test.cpp
 */
#include "app_rfid_test.h"
#include "../common_define.h"
#include "../utilities/rfid_service/rfid_service.h"
#include <rc522.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>


using namespace MOONCAKE::USER_APP;


void RFID_Test::onSetup()
{
    setAppName("RFID_Test");
    setAllowBgRunning(false);

    APP_RFID_TEST::Data_t default_data;
    _data = default_data;

    _data.hal = (HAL::HAL*)getUserData();

    /* Freeze the write payload once: WRITE_TEXT, zero padded to 16
       bytes (MIFARE block / 4 NTAG pages) */
    const char* text = APP_RFID_TEST::WRITE_TEXT;
    for (int i = 0; i < 16 && text[i] != '\0'; i++)
        _data.write_payload[i] = (uint8_t)text[i];
}


void RFID_Test::onCreate()
{
    _log("onCreate");

    _data.displayed_sn = RFID_SERVICE::last_scanned_sn();
    if (_data.displayed_sn != 0)
        _gui.renderReadPage(_data.displayed_sn);
    else
        _gui.renderReadPage();
}


/* Non-blocking swipe detection, one sample per call. A card lying on
   the screen keeps tp "touched" for seconds - the previous blocking
   wait-for-release version deadlocked the whole write page there. */
bool RFID_Test::_swipe_tick()
{
    if (!_data.hal->tp.isTouched())
    {
        if (!_data.touch_tracking)
            return false;

        /* Touch session just ended - judge the gesture now */
        _data.touch_tracking = false;
        const int dx = _data.touch_last_x - _data.touch_start_x;
        const int dy = _data.touch_last_y - _data.touch_start_y;
        return (dx <= -50 || dx >= 50) && (std::abs(dx) > std::abs(dy) * 3 / 2);
    }

    _data.hal->tp.update();
    const auto p = _data.hal->tp.getTouchPointBuffer();

    if (!_data.touch_tracking)
    {
        _data.touch_tracking = true;
        _data.touch_start_x = _data.touch_last_x = p.x;
        _data.touch_start_y = _data.touch_last_y = p.y;
    }
    else
    {
        _data.touch_last_x = p.x;
        _data.touch_last_y = p.y;
    }

    return false;
}


void RFID_Test::_enter_write_page()
{
    _data.write_state = APP_RFID_TEST::WriteState::IDLE;
    /* Pause the always-on scan service before touching the shared
       RC522 handle - pause_scan() waits out the in-flight poll cycle */
    if (!_data.scan_paused)
    {
        RFID_SERVICE::pause_scan();
        _data.scan_paused = true;
    }
    _gui.renderWriteIdle(APP_RFID_TEST::WRITE_TEXT);
}


void RFID_Test::_leave_write_page()
{
    if (_data.scan_paused)
    {
        RFID_SERVICE::resume_scan();
        _data.scan_paused = false;
    }
}


/* Full write flow for one probed tag: type dispatch via SAK ->
   (auth +) write -> read-back verify. Runs while the scan service is
   paused, takes well under a second. */
void RFID_Test::_do_write(const void* tag_info)
{
    const rc522_tag_info_t* tag = (const rc522_tag_info_t*)tag_info;
    rc522_handle_t rc522 = RFID_SERVICE::reader();

    _log("tag probed: SAK=0x%02x UID len=%u", tag->sak, tag->uid_len);

    _gui.renderWriteProgress();

    char sn_buf[24];
    snprintf(sn_buf, sizeof(sn_buf), "SN: %llu", (unsigned long long)tag->serial_number);

    const uint8_t sak = tag->sak;
    bool ok = false;

    if ((sak & 0x08) != 0)
    {
        /* ---- MIFARE Classic: auth with factory transport key A, write
           block 4 (first data block of sector 1 - never block 0
           (manufacturer) or 3 (sector trailer, holds the keys)) ---- */
        const bool is_4k = ((sak & 0x1F) == 0x18);
        static const uint8_t transport_key[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
        const uint8_t block = 4;

        if (rc522_mfc_auth(rc522, tag, block, transport_key, false) != ESP_OK)
        {
            snprintf(_data.write_line1, sizeof(_data.write_line1), "Auth failed (key A)");
            snprintf(_data.write_line2, sizeof(_data.write_line2), "Factory key only");
        }
        else if (rc522_mfc_write_block(rc522, block, _data.write_payload) != ESP_OK)
        {
            snprintf(_data.write_line1, sizeof(_data.write_line1), "Write NAK");
            snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
        }
        else
        {
            uint8_t readback[16];
            if (rc522_mfc_read_block(rc522, block, readback) == ESP_OK &&
                memcmp(readback, _data.write_payload, 16) == 0)
            {
                ok = true;
                snprintf(_data.write_line1, sizeof(_data.write_line1), "%s block %d", is_4k ? "MIFARE 4K" : "MIFARE 1K", block);
                snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
            }
            else
            {
                snprintf(_data.write_line1, sizeof(_data.write_line1), "Verify failed");
                snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
            }
        }
    }
    else if (sak == 0x00 || sak == 0x11)
    {
        /* ---- NTAG21x / MIFARE Ultralight: no auth on factory tags,
           write pages 4-7 (16 bytes = start of the user area) ---- */
        ok = true;
        const char* fail_reason = "";
        for (int p = 0; p < 4; p++)
        {
            if (rc522_ntag_write_page(rc522, 4 + p, _data.write_payload + p * 4) != ESP_OK)
            {
                ok = false;
                fail_reason = "Page write NAK";
                break;
            }
        }

        if (ok)
        {
            uint8_t readback[16];
            if (rc522_ntag_read(rc522, 4, readback) == ESP_OK &&
                memcmp(readback, _data.write_payload, 16) == 0)
            {
                snprintf(_data.write_line1, sizeof(_data.write_line1), "NTAG pages 4-7");
                snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
            }
            else
            {
                ok = false;
                snprintf(_data.write_line1, sizeof(_data.write_line1), "Verify failed");
                snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
            }
        }
        else
        {
            snprintf(_data.write_line1, sizeof(_data.write_line1), "%s", fail_reason);
            snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
        }
    }
    else
    {
        /* Anything else (DESFire SAK 0x20, dual-interface, ...) */
        snprintf(_data.write_line1, sizeof(_data.write_line1), "Unsupported SAK 0x%02X", sak);
        snprintf(_data.write_line2, sizeof(_data.write_line2), "%s", sn_buf);
    }

    _log("write %s: SAK=0x%02x %s / %s", ok ? "ok" : "FAIL", sak, _data.write_line1, _data.write_line2);

    /* Result feedback: happy double-beep on success, low buzz on fail */
    if (ok)
    {
        _data.hal->buzz.tone(4000, 80);
        delay(100);
        _data.hal->buzz.tone(5000, 120);
    }
    else
    {
        _data.hal->buzz.tone(2000, 250);
    }

    _data.write_ok = ok;
    _data.write_state = APP_RFID_TEST::WriteState::RESULT;
    _data.write_result_shown_ms = millis();
    _data.last_written_sn = tag->serial_number;
    _gui.renderWriteResult(ok, _data.write_line1, _data.write_line2);

    /* Hand the reader back to the always-on scan service (it will
       immediately re-scan this card - buzz + SN update, same as any
       tap). The next write re-pauses it on the next IDLE probe. */
    _leave_write_page();
}


void RFID_Test::onRunning()
{
    /* If button pressed */
    if (!_data.hal->encoder.btn.read())
    {
        /* Hold until button release */
        while (!_data.hal->encoder.btn.read())
            delay(5);

        /* Bye */
        _leave_write_page();
        destroyApp();
        return;
    }

    /* Horizontal swipe flips READ <-> WRITE (non-blocking sample) */
    if (_swipe_tick())
    {
        _data.page = 1 - _data.page;
        if (_data.page == 1)
            _enter_write_page();
        else
        {
            _leave_write_page();
            if (_data.displayed_sn != 0)
                _gui.renderReadPage(_data.displayed_sn);
            else
                _gui.renderReadPage();
        }
        return;
    }

    if (_data.page == 0)
    {
        /* READ page: mirror the always-on scan service */
        uint64_t current = RFID_SERVICE::last_scanned_sn();
        if (current != 0 && current != _data.displayed_sn)
        {
            _data.displayed_sn = current;
            _gui.renderReadPage(_data.displayed_sn);
        }
        delay(20);
    }
    else
    {
        /* WRITE page */
        switch (_data.write_state)
        {
            case APP_RFID_TEST::WriteState::IDLE:
            {
                if (!_data.scan_paused)
                {
                    RFID_SERVICE::pause_scan();
                    _data.scan_paused = true;
                }

                /* Probe for a card, throttled - the probe is a burst of
                   I2C traffic on a bus the touch controller shares */
                if (millis() - _data.last_probe_ms < 60)
                {
                    delay(10);
                    return;
                }
                _data.last_probe_ms = millis();

                rc522_tag_info_t tag;
                const esp_err_t probe = rc522_tag_probe(RFID_SERVICE::reader(), &tag);
                if (probe == ESP_OK)
                {
                    /* Same card still lying on the reader: don't rewrite
                       in a loop - wait for it to be taken away */
                    if (tag.serial_number != _data.last_written_sn)
                        _do_write(&tag);
                    else
                        delay(20);
                }
                else
                {
                    /* Field empty again - allow the next card (or the
                       same one re-placed) to be written */
                    _data.last_written_sn = 0;
                    delay(10);
                }
                break;
            }

            case APP_RFID_TEST::WriteState::RESULT:
                /* Show the result for 3s, then go back to waiting for
                   the next card (user may keep the same card on the
                   reader - it just gets rewritten with the same text) */
                if (millis() - _data.write_result_shown_ms > 3000)
                {
                    _data.write_state = APP_RFID_TEST::WriteState::IDLE;
                    _gui.renderWriteIdle(APP_RFID_TEST::WRITE_TEXT);
                }
                delay(20);
                break;
        }
    }
}


void RFID_Test::onDestroy()
{
    /* Safety net: never leave the boot-time scan service paused */
    _leave_write_page();
    _log("onDestroy");
}
