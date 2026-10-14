/**
 * @file app_more_menu.h
 * @brief 答案之书 (The Book of Answers): 默想问题 → 轻触屏幕翻书 →
 *        随机揭晓一条答案 (翻页轮转减速动画 + 音效). 全离线, 答案集
 *        见 answers_data.h. 旋钮也可触发翻书; 按钮退出 (通用约定).
 *        (2026-10-14 由股票自选 app 改造; 屏保已有自选股页, 菜单位
 *         置让给答案之书)
 */
#pragma once
#include "../app.h"
#include "../../hal/hal.h"
#include "gui/gui_more_menu.h"

namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace MORE_MENU
        {
            enum class State { PROMPT, REVEALED };
        } // namespace MORE_MENU

        class MoreMenu : public APP_BASE
        {
            private:
                const char* _tag = "answer";

                void _flip();
                void _render_prompt();
                void _render_answer(const char* answer, bool revealed);
                void _render();

            public:
                MORE_MENU::State _state = MORE_MENU::State::PROMPT;
                int _last_answer = -1;
                HAL::HAL* _hal = nullptr;

                GUI_MoreMenu _gui; /* 框架需要; 本 app 直接画在 canvas 上 */

                GUI_Base* getGui() override { return &_gui; }

                void onSetup();
                void onCreate();
                void onRunning();
                void onDestroy();
        };
    }
}
