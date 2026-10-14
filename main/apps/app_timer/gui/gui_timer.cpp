/**
 * @file gui_timer.cpp
 */
#include "gui_timer.h"
#include "../../common_define.h"
#include <cstdio>
#include <cmath>

/* ------------------------------------------------------------------ */
/* 分段环参数 (借鉴 omiya-bonsai/M5DIAL-Color-CountDown-Timer):        */
/* 20 段, 段间 1.6° 缝隙, 环带 r94-112, 内圈辅助圆 r82                  */
/* ------------------------------------------------------------------ */
static constexpr int   RING_SEGMENTS      = 20;
static constexpr float SEGMENT_GAP_DEG    = 1.6f;
static constexpr int   RING_OUTER_R       = 112;
static constexpr int   RING_INNER_R       = 94;
static constexpr int   GUIDE_R            = 82;

/* VBT20 风格离散调色板: 蓝→天→青→绿→黄绿→黄→琥珀→橙→橙红→红
 * (每色 2 段), 原项目同源; 暗段用夜空系深灰紫 */
static const uint8_t RING_PALETTE[RING_SEGMENTS][3] = {
    {50, 140, 255}, {50, 140, 255},
    {45, 185, 255}, {45, 185, 255},
    {40, 225, 235}, {40, 225, 235},
    {65, 220, 120}, {65, 220, 120},
    {150, 220, 70}, {150, 220, 70},
    {235, 210, 55}, {235, 210, 55},
    {255, 180, 45}, {255, 180, 45},
    {255, 145, 40}, {255, 145, 40},
    {255, 105, 45}, {255, 105, 45},
    {250, 75, 70},  {250, 75, 70},
};

static uint16_t to565(uint8_t r, uint8_t g, uint8_t b)
{
    return lgfx::color565(r, g, b);
}

void GUI_Timer::_draw_ring(float ratio, bool lead_blink_on)
{
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    int active = (int)ceilf(ratio * RING_SEGMENTS);
    if (active < 0) active = 0;
    if (active > RING_SEGMENTS) active = RING_SEGMENTS;
    const int first_active = RING_SEGMENTS - active;

    const uint16_t col_dim = to565(0x3A, 0x39, 0x52);

    for (int i = 0; i < RING_SEGMENTS; i++)
    {
        const float a0 = -90.0f + i * (360.0f / RING_SEGMENTS) + SEGMENT_GAP_DEG;
        const float a1 = -90.0f + (i + 1) * (360.0f / RING_SEGMENTS) - SEGMENT_GAP_DEG;

        uint16_t c = (i >= first_active) ? to565(RING_PALETTE[i][0], RING_PALETTE[i][1], RING_PALETTE[i][2])
                                         : col_dim;
        /* 运行时前沿段闪烁 (时间快见底时只剩它跳动, 很直观) */
        if (lead_blink_on && i == first_active && active > 0)
            c = col_dim;

        _canvas->fillArc(120, 120, RING_INNER_R, RING_OUTER_R, a0, a1, c);
    }

    /* 内圈辅助圆 */
    _canvas->drawCircle(120, 120, GUIDE_R, col_dim);
}

void GUI_Timer::_draw_status(int state)
{
    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);

    uint16_t c;
    const char* label;
    switch (state)
    {
        case 1:  label = "运行中"; c = to565(0x50, 0xDC, 0x78); break;
        case 2:  label = "已暂停"; c = to565(0xFF, 0xBE, 0x3C); break;
        case 3:  label = "时间到"; c = to565(0xFA, 0x4B, 0x46); break;
        default: label = "就绪";   c = to565(0x78, 0xB4, 0xFF); break;
    }
    _canvas->setTextColor(c);
    _canvas->drawCenterString(label, 120, 56);
}

void GUI_Timer::_draw_digits(int displayMinutes, int displaySeconds,
                              int selectedField, bool showDigits)
{
    _canvas->setFont(&fonts::Font0);
    _canvas->setTextSize(4);
    const int digit_h = _canvas->fontHeight();
    const int top_y = 104 - digit_h / 2;

    if (!showDigits)
        return;

    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", displayMinutes, displaySeconds);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(buf, 120, top_y);

    /* EDIT/PAUSED: 选中的字段下画指示线 (MM:SS 共 120px: 分钟 60-108,
       冒号 108-132, 秒 132-180) */
    if (selectedField >= 0)
    {
        const uint16_t sel = to565(0x8A, 0xE0, 0xF7);
        const int y = top_y + digit_h + 4;
        if (selectedField == 0)
            _canvas->fillRect(60, y, 48, 3, sel);
        else
            _canvas->fillRect(132, y, 48, 3, sel);
    }
}

void GUI_Timer::_draw_sub_info(int total_minutes, int percent)
{
    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);
    _canvas->setTextColor(to565(0x9F, 0xA3, 0xC8));

    char info[40];
    snprintf(info, sizeof(info), "共 %d 分钟 · 剩 %d%%", total_minutes, percent);
    /* 数字块底部 120, 药丸顶部 159: 居中放文字 (16px) → y132,
       上下留隙 12/11px 均衡 */
    _canvas->drawCenterString(info, 120, 132);
}

void GUI_Timer::_draw_pill(const std::string& pillLabel)
{
    const int pill_y = 174;
    const int pill_h = 30;

    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);
    const int text_w = _canvas->textWidth(pillLabel.c_str());
    int pill_w = text_w + 44;
    if (pill_w < 104) pill_w = 104;

    _canvas->fillSmoothRoundRect(120 - pill_w / 2, pill_y - pill_h / 2,
                                  pill_w, pill_h, pill_h / 2, TFT_WHITE);
    const int text_h = _canvas->fontHeight();
    _canvas->setTextColor(TFT_BLACK);
    _canvas->drawCenterString(pillLabel.c_str(), 120, pill_y - text_h / 2);
}

void GUI_Timer::init()
{
}

void GUI_Timer::renderPage(int displayMinutes, int displaySeconds, int selectedField,
                            const std::string& pillLabel, bool showDigits,
                            float ratio, bool leadBlinkOn, int state, int totalMinutes)
{
    /* 夜空底色, 与屏保/答案之书一致 */
    _canvas->fillScreen(to565(0x22, 0x21, 0x30));

    _draw_ring(ratio, leadBlinkOn && ((millis() / 650) % 2) != 0);
    _draw_status(state);
    _draw_digits(displayMinutes, displaySeconds, selectedField, showDigits);

    const int percent = (int)lroundf((ratio < 0 ? 0 : (ratio > 1 ? 1 : ratio)) * 100.0f);
    _draw_sub_info(totalMinutes, percent);

    _draw_pill(pillLabel);

    _canvas->pushSprite(0, 0);
}
