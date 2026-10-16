/**
 * @file gui_rfid_test.h
 * @author Forairaaaaa
 * @brief
 * @version 0.1
 * @date 2023-08-03
 *
 * @copyright Copyright (c) 2023
 *
 */
#pragma once
#include "../../utilities/gui_base/gui_base.h"


class GUI_RFID_Test : public GUI_Base
{
    private:
        void _draw_tabs(const int& active_page);
        void _draw_page_body();

    public:
        static constexpr int PAGE_READ = 0;
        static constexpr int PAGE_WRITE = 1;

        void init() override;

        /* Read page: idle hint / scanned SN + type + card content */
        void renderReadPage();
        void renderReadPage(const uint64_t& sn, const char* type_name, const char* content);

        /* Write page: idle (shows the text about to be written), in-progress, result */
        void renderWriteIdle(const char* text);
        void renderWriteProgress();
        void renderWriteResult(const bool& ok, const char* line1, const char* line2);
};
