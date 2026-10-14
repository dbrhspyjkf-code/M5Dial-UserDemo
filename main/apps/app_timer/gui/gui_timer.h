/**
 * @file gui_timer.h
 * @brief Renderer for the Timer app. Pure display — takes primitive
 * values, draws them. No state lives here.
 *
 * 视觉借鉴 omiya-bonsai/M5DIAL-Color-CountDown-Timer (MIT):
 * 20 段 VBT20 风格彩色分段环随剩余时间从顶部顺时针消退, 运行时前沿
 * 段闪烁; 配色适配本项目夜空底色.
 */
#pragma once
#include "../../utilities/gui_base/gui_base.h"
#include <string>


class GUI_Timer : public GUI_Base
{
    private:
        void _draw_ring(float ratio, bool lead_blink_on);
        void _draw_status(int state);
        void _draw_digits(int displayMinutes, int displaySeconds,
                          int selectedField, bool showDigits);
        void _draw_sub_info(int total_minutes, int percent);
        void _draw_pill(const std::string& pillLabel);

    public:
        /* 状态枚举值与 TIMER::State 一致: 0=EDIT 1=RUNNING 2=PAUSED 3=DONE */
        void init() override;

        /**
         * @brief Render the timer page
         *
         * @param displayMinutes minutes value to show
         * @param displaySeconds seconds value to show
         * @param selectedField  0 = minutes highlighted, 1 = seconds, -1 = none
         * @param pillLabel      pill button text (开始/暂停/继续/重置)
         * @param showDigits     false to blank digits (DONE-state blink)
         * @param ratio          remaining/total (0..1), drives the color ring
         * @param leadBlinkOn    running-state leading segment blink phase
         * @param state          TIMER::State value (0..3)
         */
        void renderPage(int displayMinutes, int displaySeconds, int selectedField,
                         const std::string& pillLabel, bool showDigits,
                         float ratio, bool leadBlinkOn, int state, int totalMinutes);
};
