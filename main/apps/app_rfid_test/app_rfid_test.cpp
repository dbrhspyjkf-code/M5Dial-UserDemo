/**
 * @file app_rfid_test.cpp
 */
#include "app_rfid_test.h"
#include "../common_define.h"
#include "../utilities/rfid_service/rfid_service.h"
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
        _gui.renderReadPage(_data.displayed_sn,
                            RFID_SERVICE::last_scanned_type_name(),
                            RFID_SERVICE::last_scanned_content());
    else
        _gui.renderReadPage();
}


/* Non-blocking swipe detection, one sample per call. A card lying on
   the screen keeps tp "touched" for seconds - a blocking
   wait-for-release would freeze the whole page there. */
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
    _log("enter write page (arming write)");
    RFID_SERVICE::clear_write_result();
    RFID_SERVICE::request_write(_data.write_payload);
    _data.write_state = APP_RFID_TEST::WriteState::IDLE;
    _gui.renderWriteIdle(APP_RFID_TEST::WRITE_TEXT);
}


void RFID_Test::_leave_write_page()
{
    RFID_SERVICE::cancel_write_request();
    RFID_SERVICE::clear_write_result();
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
                _gui.renderReadPage(_data.displayed_sn,
                                    RFID_SERVICE::last_scanned_type_name(),
                                    RFID_SERVICE::last_scanned_content());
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
            _gui.renderReadPage(_data.displayed_sn,
                                RFID_SERVICE::last_scanned_type_name(),
                                RFID_SERVICE::last_scanned_content());
        }
        delay(20);
    }
    else
    {
        /* WRITE page: the write itself runs inside RFID_SERVICE's scan
           event handler; poll for its result */
        switch (_data.write_state)
        {
            case APP_RFID_TEST::WriteState::IDLE:
                if (RFID_SERVICE::write_result_ready())
                {
                    const bool ok = RFID_SERVICE::write_ok();
                    _gui.renderWriteResult(ok,
                                           RFID_SERVICE::write_detail_line1(),
                                           RFID_SERVICE::write_detail_line2());
                    _data.write_state = APP_RFID_TEST::WriteState::RESULT;
                    _data.write_result_shown_ms = millis();
                }
                delay(20);
                break;

            case APP_RFID_TEST::WriteState::RESULT:
                /* Show the result for 3s, then re-arm for the next card
                   (the scan service only fires for a tag that re-enters
                   the field, so the same card lying on the reader will
                   not loop) */
                if (millis() - _data.write_result_shown_ms > 3000)
                {
                    RFID_SERVICE::clear_write_result();
                    RFID_SERVICE::request_write(_data.write_payload);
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
    /* Never leave a write armed behind us */
    _leave_write_page();
    _log("onDestroy");
}
