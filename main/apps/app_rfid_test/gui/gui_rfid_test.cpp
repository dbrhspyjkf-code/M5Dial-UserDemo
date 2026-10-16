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
    _canvas->drawCenterString("READ", 89, 59);
    _canvas->setTextColor(active_page == PAGE_WRITE ? _theme_color : TFT_DARKGRAY);
    _canvas->drawCenterString("WRITE", 151, 59);

    _canvas->setTextColor(TFT_WHITE);
}


/* Shared page frame: colored disc + top icon + tabs + white info
   bubble. Callers draw the bubble content and finish with
   drawCircle/pushSprite. */
void GUI_RFID_Test::_draw_page_body()
{
    _canvas->fillScreen(TFT_DARKGRAY);
    _canvas->fillSmoothCircle(120, 120, 120, _theme_color);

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

    BasicObeject_t bubble;
    bubble.x = 120;
    bubble.y = 126;
    bubble.width = 220;
    bubble.height = 140;
    _canvas->fillSmoothRoundRect(bubble.x - bubble.width / 2, bubble.y - bubble.height / 2, bubble.width, bubble.height, 36, TFT_WHITE);

    _canvas->setTextColor(_theme_color);
    _canvas->drawCenterString("RFID READ", bubble.x, bubble.y - 48);
    _canvas->drawCenterString("Place Your RFID", bubble.x, bubble.y - 8);
    _canvas->drawCenterString("Card Above Screen", bubble.x, bubble.y + 18);
    _canvas->drawCenterString("To Read", bubble.x, bubble.y + 44);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderReadPage(const uint64_t& sn, const char* type_name, const char* content)
{
    _draw_page_body();
    _draw_tabs(PAGE_READ);

    BasicObeject_t bubble;
    bubble.x = 120;
    bubble.y = 126;
    bubble.width = 220;
    bubble.height = 140;
    _canvas->fillSmoothRoundRect(bubble.x - bubble.width / 2, bubble.y - bubble.height / 2, bubble.width, bubble.height, 36, TFT_WHITE);

    char string_buffer[40];
    snprintf(string_buffer, 40, "SN: %" PRIu64 "", sn);

    _canvas->setTextColor(_theme_color);
    _canvas->drawCenterString("TAG SCANNED", bubble.x, bubble.y - 52);
    _canvas->drawCenterString(string_buffer, bubble.x, bubble.y - 22);
    if (strlen(type_name) > 0)
        _canvas->drawCenterString(type_name, bubble.x, bubble.y + 8);

    /* Content preview: text / Empty / hex, or a dash when the type has
       no readable user data (phone HCE etc.) */
    char content_line[44];
    snprintf(content_line, sizeof(content_line), "%s",
             (strlen(content) > 0) ? content : "- no data -");
    _canvas->drawCenterString(content_line, bubble.x, bubble.y + 38);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteIdle(const char* text)
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    BasicObeject_t bubble;
    bubble.x = 120;
    bubble.y = 126;
    bubble.width = 220;
    bubble.height = 140;
    _canvas->fillSmoothRoundRect(bubble.x - bubble.width / 2, bubble.y - bubble.height / 2, bubble.width, bubble.height, 36, TFT_WHITE);

    char string_buffer[40];
    snprintf(string_buffer, 40, "Text: %s", text);

    _canvas->setTextColor(_theme_color);
    _canvas->drawCenterString("RFID WRITE", bubble.x, bubble.y - 48);
    _canvas->drawCenterString(string_buffer, bubble.x, bubble.y - 8);
    _canvas->drawCenterString("Place Card Above", bubble.x, bubble.y + 18);
    _canvas->drawCenterString("Screen To Write", bubble.x, bubble.y + 44);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteProgress()
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    BasicObeject_t bubble;
    bubble.x = 120;
    bubble.y = 126;
    bubble.width = 220;
    bubble.height = 140;
    _canvas->fillSmoothRoundRect(bubble.x - bubble.width / 2, bubble.y - bubble.height / 2, bubble.width, bubble.height, 36, TFT_WHITE);

    _canvas->setTextColor(_theme_color);
    _canvas->drawCenterString("RFID WRITE", bubble.x, bubble.y - 48);
    _canvas->drawCenterString("WRITING...", bubble.x, bubble.y - 8);
    _canvas->drawCenterString("Keep Card In Place", bubble.x, bubble.y + 18);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}


void GUI_RFID_Test::renderWriteResult(const bool& ok, const char* line1, const char* line2)
{
    _draw_page_body();
    _draw_tabs(PAGE_WRITE);

    BasicObeject_t bubble;
    bubble.x = 120;
    bubble.y = 126;
    bubble.width = 220;
    bubble.height = 140;
    _canvas->fillSmoothRoundRect(bubble.x - bubble.width / 2, bubble.y - bubble.height / 2, bubble.width, bubble.height, 36, TFT_WHITE);

    /* Result badge */
    const uint32_t badge_color = ok ? TFT_DARKGREEN : TFT_RED;
    _canvas->fillSmoothRoundRect(120 - 70, bubble.y - 58, 140, 30, 12, badge_color);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(ok ? "WRITE OK" : "WRITE FAIL", 120, bubble.y - 51);

    _canvas->setTextColor(_theme_color);
    _canvas->drawCenterString(line1, bubble.x, bubble.y - 4);
    if (strlen(line2) > 0)
        _canvas->drawCenterString(line2, bubble.x, bubble.y + 24);

    _canvas->drawCircle(120, 120, 120, TFT_DARKGRAY);
    _canvas->pushSprite(0, 0);
}
