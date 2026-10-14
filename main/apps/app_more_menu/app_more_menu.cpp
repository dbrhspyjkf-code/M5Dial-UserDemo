/**
 * @file app_more_menu.cpp
 */
#include "app_more_menu.h"
#include "answers_data.h"
#include "../common_define.h"
#include "esp_system.h"
#include "esp_random.h"


using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::MORE_MENU;


void MoreMenu::onSetup()
{
    setAppName("AnswerBook");
    setAllowBgRunning(false);
    _hal = (HAL::HAL*)getUserData();
}


void MoreMenu::onCreate()
{
    _log("onCreate");
    _state = State::PROMPT;
    _render();
}


/* ------------------------------------------------------------------ */
/* 渲染: 夜空风格与屏保一致 (深蓝紫底 + 星点 + 青色主题)                */
/* ------------------------------------------------------------------ */

static void _draw_bg(HAL::HAL* hal)
{
    auto* cv = hal->canvas;
    cv->fillScreen(lgfx::color565(0x22, 0x21, 0x30));
    static const struct { int16_t x, y; } STARS[] = {
        {46, 60}, {196, 52}, {210, 130}, {30, 150}, {80, 200}, {160, 26},
    };
    for (const auto& s : STARS)
        cv->drawPixel(s.x, s.y, lgfx::color565(0x46, 0x52, 0x7E));
    cv->drawPixel(196, 52, lgfx::color565(0x6C, 0x7F, 0xB8));
    /* 框架约束: 共享 canvas, 上个 app 可能遗留字体/字号, 显式重置 */
    cv->setFont(&fonts::Font0);
    cv->setTextSize(1);
}

void MoreMenu::_render_prompt()
{
    _draw_bg(_hal);
    auto* cv = _hal->canvas;

    cv->setFont(GUI_FONT_CN_BIG);
    cv->setTextColor(lgfx::color565(0x8A, 0xE0, 0xF7));
    cv->drawCenterString("答案之书", 120, 74);

    cv->setFont(GUI_FONT_CN_SMALL);
    cv->setTextColor(lgfx::color565(0x9F, 0xA3, 0xC8));
    cv->drawCenterString("在心中默想你的问题", 120, 122);
    cv->setTextColor(lgfx::color565(0x8B, 0x87, 0xF0));
    cv->drawCenterString("轻触屏幕 翻开答案", 120, 150);

    cv->pushSprite(0, 0);
}

void MoreMenu::_render_answer(const char* answer, bool revealed)
{
    _draw_bg(_hal);
    auto* cv = _hal->canvas;

    cv->setFont(GUI_FONT_CN_BIG);
    /* 翻页中的答案暗一些, 揭晓时亮青色 - 轮转→定格有层次感 */
    cv->setTextColor(revealed ? lgfx::color565(0x8A, 0xE0, 0xF7)
                              : lgfx::color565(0x6A, 0x6E, 0x92));
    cv->drawCenterString(answer, 120, 104);

    if (revealed)
    {
        cv->setFont(GUI_FONT_CN_SMALL);
        cv->setTextColor(lgfx::color565(0x9F, 0xA3, 0xC8));
        cv->drawCenterString("轻触 再问一次", 120, 170);
    }

    cv->pushSprite(0, 0);
}

void MoreMenu::_render()
{
    if (_state == State::PROMPT)
        _render_prompt();
    /* REVEALED 状态的画面由 _flip() 结束时定格, 1Hz 重绘无必要 */
}


/* ------------------------------------------------------------------ */
/* 翻书: 答案快速轮转 + 减速 + 滴答声, 定格时避开上一条               */
/* ------------------------------------------------------------------ */

void MoreMenu::_flip()
{
    /* 先显示轮转 (音调随减速升高, 翻书感) */
    uint32_t step_ms = 45;
    int idx = 0;
    for (int i = 0; i < 14; i++)
    {
        idx = (int)(esp_random() % ANSWER_COUNT);
        _render_answer(ANSWERS[idx], false);
        _hal->buzz.tone(2400 + i * 130, 14);
        delay(step_ms);
        step_ms += 12;
    }

    /* 定格: 避开上一条 */
    int final_idx = idx;
    for (int guard = 0; guard < 8 && final_idx == _last_answer; guard++)
        final_idx = (int)(esp_random() % ANSWER_COUNT);
    _last_answer = final_idx;
    _state = State::REVEALED;

    _render_answer(ANSWERS[final_idx], true);
    /* 揭晓音: 两个上行短音 */
    _hal->buzz.tone(660, 70);
    delay(80);
    _hal->buzz.tone(990, 110);
}


void MoreMenu::onRunning()
{
    /* 轻触或旋转旋钮 → 翻书; 触摸要等松开, 避免连触发 */
    bool ask = false;

    if (_hal->tp.isTouched())
    {
        delay(20);
        if (_hal->tp.isTouched())
        {
            ask = true;
            while (_hal->tp.isTouched())
            {
                _hal->tp.update();
                delay(5);
            }
        }
    }

    if (!ask && _hal->encoder.wasMoved(true))
        ask = true;

    if (ask)
        _flip();

    /* If button pressed: quit, unconditionally (same convention as every other app) */
    if (!_hal->encoder.btn.read())
    {
        while (!_hal->encoder.btn.read())
            delay(5);

        destroyApp();
    }
}


void MoreMenu::onDestroy()
{
    _log("onDestroy");

    /* Shared canvas: leave text size back at the default so the launcher's
       tag rendering isn't left using whatever size this app last drew with. */
    _hal->canvas->setTextSize(1);
}
