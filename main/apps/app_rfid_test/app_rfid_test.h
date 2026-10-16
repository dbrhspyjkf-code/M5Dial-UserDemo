/**
 * @file app_rfid_test.h
 * @brief Two-page RFID tool: page 0 READ (viewer of RFID_SERVICE's scan
 * state), page 1 WRITE (place-a-card writer for MIFARE Classic /
 * NTAG tags, using the RC522 write API on the service's shared
 * handle). Does NOT own an RC522 handle itself - RFID_SERVICE owns
 * the one shared handle, created once at boot in main.cpp.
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
               factory blank), NTAG/Ultralight -> pages 4-7 (start of
               the user area). */
            static constexpr const char* WRITE_TEXT = "M5Dial";

            enum class WriteState
            {
                IDLE,      /* waiting for a card, probing */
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
                bool write_ok = false;
                char write_line1[32] = { 0 };
                char write_line2[32] = { 0 };
                uint8_t write_payload[16] = { 0 };

                /* Whether we currently hold the RC522 paused (write page) */
                bool scan_paused = false;
                uint32_t last_probe_ms = 0;

                /* Non-blocking swipe tracker: a card lying on the screen
                   holds the touch controller "touched" indefinitely - a
                   blocking wait-for-release would freeze the probe loop,
                   so the swipe is assembled sample-by-sample instead. */
                bool touch_tracking = false;
                int touch_start_x = 0;
                int touch_start_y = 0;
                int touch_last_x = 0;
                int touch_last_y = 0;

                /* SN of the last written card. While it stays in the
                   field the IDLE probe skips rewriting (the result page
                   returns to IDLE after 3s and would otherwise rewrite
                   + double-beep in a loop); cleared once the field is
                   empty again. */
                uint64_t last_written_sn = 0;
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
                void _do_write(const void* tag_info);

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
