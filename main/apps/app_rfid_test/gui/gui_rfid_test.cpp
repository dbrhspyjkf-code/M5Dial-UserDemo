/**
 * @file gui_rfid_test.cpp
 * @author Forairaaaaa
 * @brief
 * @version 0.1
 * @date 2023-08-03
 *
 * @copyright Copyright (c) 2023
 *
 */
#include "gui_rfid_test.h"
#include <inttypes.h>
#include <cstdio>
#include <cstring>

#define delay(ms) SDL_Delay(ms)


/* Two small pills under the top icon: READ | WRITE, both on white
   pills; the active page gets theme-colored text, the inactive one
   dark gray, so the current page is obvious from any angle. */
void GUI_RFID_Test::_draw_tabs(const int& active_page)
{
    _canvas->fillSmoothRoundRect(60, 52, 58, 24, 10, TFT_WHITE);
    _canvas->fillSmoothRoundRect(122, 52, 58, 24, 10, TFT_WHITE);

    _canvas->setTextColor(active_page == PAGE_READ ? _theme_color : TFT_DARKGRAY);
    _canvas->drawCenterString("READ", 89, 56);
    _canvas->setTextColor(active_page == PAGE_WRITE ? _theme_color : TFT_DARKGRAY);
    _canvas->drawCenterString("WRITE", 151, 56);

    _canvas->setTextColor(TFT_WHITE);
}


/* Shared page frame: colored disc + top icon + tabs. No bubble - the
   page content renders directly on the disc in white, on the project's
   standard 16px font (this GUI previously inherited whatever font the
   launcher left behind, which blew the text past the disc edge). */
void GUI_RFID_Test::_draw_page_body()
{
    _canvas->fillScreen(TFT_DARKGRAY);
    _canvas->fillSmoothCircle(120, 120, 120, _theme_color);

    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);

    _draw_top_icon();
}


void GUI_RFID_Test::init()
{
    renderReadPage();
}


void GUI_RFID_Test::renderReadPage()
{
    _draw_page_body();
    _draw_tabs(PAGE_READ);

    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString("RFID READ", 120, 92);
    _canvas->drawCenterString("Place Your RFID", 120, 124);
    _canvas->drawCenterString("Card Above Screen", 120, 150);
    _canvas->drawCenterString("To Read", 120, 176);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderReadPage(const uint64_t& sn, const char* type_name, const char* content)
{
    _draw_page_body();
    _draw_tabs(PAGE_READ);

    char string_buffer[40];
    snprintf(string_buffer, 40, "SN: %" PRIu64 "", sn);

    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString("TAG SCANNED", 120, 90);
    _canvas->drawCenterString(string_buffer, 120, 118);
    if (strlen(type_name) > 0)
        _canvas->drawCenterString(type_name, 120, 146);

    /* Content preview: text / Empty / hex, or a dash when the type has
       no readable user data (phone HCE etc.) */
    char content_line[44];
    snprintf(content_line, sizeof(content_line), "%s",
             (strlen(content) > 0) ? content : "- no data -");
    _canvas->drawCenterString(content_line, 120, 174);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteIdle(const char* text)
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    char string_buffer[40];
    snprintf(string_buffer, 40, "Text: %s", text);

    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString("RFID WRITE", 120, 92);
    _canvas->drawCenterString(string_buffer, 120, 124);
    _canvas->drawCenterString("Place Card Above", 120, 150);
    _canvas->drawCenterString("Screen To Write", 120, 176);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteProgress()
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString("RFID WRITE", 120, 92);
    _canvas->drawCenterString("WRITING...", 120, 124);
    _canvas->drawCenterString("Keep Card In Place", 120, 150);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteResult(const bool& ok, const char* line1, const char* line2)
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    /* Result badge */
    const uint32_t badge_color = ok ? TFT_DARKGREEN : TFT_RED;
    _canvas->fillSmoothRoundRect(120 - 70, 92, 140, 30, 12, badge_color);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(ok ? "WRITE OK" : "WRITE FAIL", 120, 99);

    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(line1, 120, 138);
    if (strlen(line2) > 0)
        _canvas->drawCenterString(line2, 120, 166);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}
