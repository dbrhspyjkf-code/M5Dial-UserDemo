/**
 * @file app_rfid_test.h
 * @brief Two-page RFID tool: page 0 READ (viewer of RFID_SERVICE's scan
 * state), page 1 WRITE (arm the next tag for writing - the write runs
 * inside RFID_SERVICE's scan event handler, where the tag is already
 * selected; this app only renders the result). Does NOT own an RC522
 * handle itself.
 */
#pragma once
#include "../app.h"
#include "../../hal/hal.h"
#include "gui/gui_rfid_test.h"


namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace APP_RFID_TEST
        {
            /* Text written to the card (ASCII, zero-padded to 16 bytes):
               MIFARE Classic -> block 4 (first data block of sector 1,
               factory blank), NTAG/Ultralight -> first 4 user pages. */
            static constexpr const char* WRITE_TEXT = "M5Dial";

            enum class WriteState
            {
                IDLE,      /* write armed, waiting for a tag */
                RESULT,    /* showing write result, timed return to IDLE */
            };

            struct Data_t
            {
                HAL::HAL* hal = nullptr;
                uint64_t displayed_sn = 0;

                /* Page state: 0 = read, 1 = write */
                int page = 0;

                /* Write sub-state */
                WriteState write_state = WriteState::IDLE;
                uint32_t write_result_shown_ms = 0;
                uint8_t write_payload[16] = { 0 };

                /* Non-blocking swipe tracker (a card lying on the screen
                   holds the touch controller "touched" indefinitely) */
                bool touch_tracking = false;
                int touch_start_x = 0;
                int touch_start_y = 0;
                int touch_last_x = 0;
                int touch_last_y = 0;
            };
        }

        class RFID_Test : public APP_BASE
        {
            private:
                const char* _tag = "rfid";

                /* Non-blocking swipe tracker, same threshold as the
                   screensaver (>=50px, |dx| > |dy| * 3/2); feeds on one
                   touch sample per onRunning frame */
                bool _swipe_tick();

                void _enter_write_page();
                void _leave_write_page();

            public:
                APP_RFID_TEST::Data_t _data;
                GUI_RFID_Test _gui;

                GUI_Base* getGui() override { return &_gui; }

                void onSetup();
                void onCreate();
                void onRunning();
                void onDestroy();
        };

    }
}
