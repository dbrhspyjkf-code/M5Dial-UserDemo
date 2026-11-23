/**
 * @file launcher.h
 * @author Forairaaaaa
 * @brief 
 * @version 0.1
 * @date 2023-07-25
 * 
 * @copyright Copyright (c) 2023
 * 
 */
#pragma once
#include "../app.h"
#include "../../hal/hal.h"
#include "../utilities/smooth_menu/src/simple_menu/simple_menu.h"
#include "launcher_render_callback.hpp"
#include "../utilities/gui_base/gui_base.h"

#include "../app_lcd_test/app_lcd_test.h"
#include "../app_temp_demo/app_temp_demo.h"
#include "../app_reachy/app_reachy.h"
#include "../app_rtc_test/app_rtc_test.h"
#include "../app_rfid_test/app_rfid_test.h"
#include "../app_set_brightness/app_set_brightness.h"
#include "../app_wifi_scan/app_wifi_scan.h"
#include "../app_more_menu/app_more_menu.h"
#include "../app_timer/app_timer.h"
#include "../app_sonos/app_sonos.h"
#include "../utilities/weather_client/weather_client.h"
#include "../utilities/agenda_client/agenda_client.h"
#include "../utilities/indices_client/indices_client.h"
#include "../utilities/stock_client/stock_client.h"
#include "../utilities/market_client/market_client.h"


namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace LAUNCHER
        {
            struct Data_t
            {
                HAL::HAL* hal = nullptr;
                SMOOTH_MENU::Simple_Menu* menu;
                LauncherRender_CB_t* menu_render_cb;

                bool screensaver_on = false;
                bool screensaver_initialized = false;
                uint32_t screensaver_last_activity_ms = 0;
                uint32_t screensaver_last_render_ms = 0;
                int64_t screensaver_last_encoder_count = 0;

                uint32_t screensaver_started_ms = 0;

                /* 多页屏保 (环形顺序 0→1→2→3→0): 0 = 时钟页,
                   1 = 股指页, 2 = 自选股页, 3 = 市场概览页 (后三者为
                   SONOS 切歌风格列表). 交互 (2026-10-14 下午需求):
                   触摸左右滑动 = 切页; 旋钮 = 列表页内选择, 时钟页 =
                   HomePod 音量调节 (2026-11-12 需求); 按钮退出; 点按
                   不再退出. 由 _screensaver_tick 写, _screensaver_render
                   读, 两者都在 launcher 任务上, 无需锁. */
                int screensaver_page = 0;
                static constexpr int SCREENSAVER_PAGES = 4;
                /* 列表页选中行 (SONOS 风格中心固定列表的选中项);
                   screensaver_list_pos 为缓动浮点位置, <0 表示下次渲染
                   直接吸附到选中项 (切页/进入时); launcher 任务私有 */
                int screensaver_list_selection = 0;
                float screensaver_list_pos = -1.0f;
                /* 编码器切页余数累加: 本编码器 1 挡 = 2 个计数 (hal 回调
                   同用 getCount()/2 换算), 而主循环轮询极快, 一挡会被拆
                   成多次 +1 - 若按原始计数切页, 一挡会连切两页转回原页.
                   累加到满整挡才切页, 余数留到下次. */
                int screensaver_encoder_pending = 0;

                /* 屏保时钟页旋钮 = HomePod 音量 (2026-11-12 需求).
                   语义照抄 AppSonos: 0.05 步进夹 [0,1], 400ms 防抖后由
                   worker 推送 (静音时上旋先解除静音 - 静音扬声器会吞掉
                   volume_set). 网络一律在 _data_worker_task 上 (见下方
                   weak-WiFi 警告), 这里只是 tick 与 worker 之间的信箱,
                   跨任务字段走 _data_lock, 惯例同 weather. */
                volatile bool volume_fetch_pending = false;   /* tick 置位, worker 取值后清除 */
                float ha_volume = -1.0f;                      /* HA 实际音量, -1 = 未知 (取值失败/未取过) */
                bool ha_muted = false;                        /* HA 实际静音状态 */
                bool volume_up_intent = false;                /* 本次手势含上旋 (推送时决定是否解除静音), worker 推送后清除 */
                uint32_t volume_last_ha_ms = 0;               /* worker 上次成功取值/推送时间 (缓存新鲜度) */
                volatile bool volume_push_pending = false;    /* tick 置位, worker 推送后清除 */
                float volume_push_value = 0.0f;               /* 待推送音量, tick 多次步进折叠为一次 HTTP */
                /* launcher 任务私有 (同 screensaver_list_selection 惯例,
                   无需锁): 防抖计时与 HUD 状态. */
                uint32_t volume_last_step_ms = 0;             /* 最后一次旋钮步进时间 (400ms 防抖基准) */
                uint32_t volume_hud_until_ms = 0;             /* HUD 显示截止 (最后步进 +1.2s) */
                bool volume_hud_visible = false;              /* 到期由 tick 重渲染擦除 */

                /* Screensaver data: weather (slow poll) + GLM 5h quota
                   (feeds the PORT A LED idle display and the screensaver
                   edge usage ring) + agenda (next Apple event/reminder
                   line, slow poll).
                   Fetched by _data_worker_task - NEVER on the launcher
                   task: on a degraded WiFi link lwip send() can block
                   for minutes (esp_http timeout_ms only covers reads),
                   which froze the whole screensaver UI including the
                   clock. */
                WEATHER_CLIENT::WeatherInfo weather;
                uint32_t weather_last_poll_ms = 0;
                uint32_t glm_last_poll_ms = 0;
                /* GLM 5h 窗口剩余百分比 (0-100), -1 = 尚无数据.
                   由 _data_worker_task 写入, 屏保渲染读取 (边缘用量环). */
                int glm_5h_remaining_pct = -1;
                /* 下一个 Apple 行程/提醒 (显示文本, 空串 = 无事项). */
                AGENDA_CLIENT::AgendaInfo agenda;
                uint32_t agenda_last_poll_ms = 0;
                /* 国内股指 (屏保股指页), 由 worker 写, 渲染读. */
                INDICES_CLIENT::IndicesInfo indices;
                uint32_t indices_last_poll_ms = 0;
                /* 自选股 (屏保第三页, hermes /api/stocks/portfolio),
                   由 worker 写, 渲染读. 空且 ok=false = 拉取失败. */
                std::vector<STOCK_CLIENT::StockItem> watchlist;
                bool watchlist_ok = false;
                uint32_t watchlist_last_poll_ms = 0;
                /* 市场概览 (屏保第四页: 比特币/黄金/美元人民币/布油). */
                MARKET_CLIENT::MarketInfo market;
                uint32_t market_last_poll_ms = 0;
                /* Set by the launcher to request an immediate poll at
                   screensaver entry; cleared by the worker. */
                volatile bool force_poll = false;
                /* 自选股页快速行情 (2026-10-14 需求):
                   watchlist_refresh_now: 进入自选股页时置位, worker 立即
                     全量拉一次 (列表+行情), 清除由 worker 完成;
                   want_fast_quotes: 交易时段 (周一至周五 9:30-11:30 /
                     13:00-15:00) 且屏保停留在自选股页时由 tick 置位,
                     worker 每 2s 只刷价格 (轻量 /quotes 端点). */
                volatile bool watchlist_refresh_now = false;
                volatile bool want_fast_quotes = false;
            };
        }

        class Launcher : public APP_BASE
        {
            private:
                const char* _tag = "launcher";

                LAUNCHER::Data_t _data;
                void _menu_init();
                void _icon_list_init();
                void _launcher_init();
                void _launcher_loop();
                void _app_open_callback(uint8_t selectedNum);
                void _simple_app_manager(MOONCAKE::APP_BASE* app, bool suppress_idle_screen = false);

                void _screensaver_tick();
                void _screensaver_render();
                /* 多页屏保: 公共背景 (夜空/星点; GLM 环仅时钟页) */
                void _screensaver_draw_backdrop();
                void _screensaver_render_clock(const struct tm& time_now,
                                               const WEATHER_CLIENT::WeatherInfo& weather,
                                               int glm_5h_pct,
                                               const std::string& agenda_text);
                void _screensaver_render_indices(const INDICES_CLIENT::IndicesInfo& indices,
                                                 int glm_5h_pct);
                void _screensaver_render_watchlist(const std::vector<STOCK_CLIENT::StockItem>& watchlist,
                                                   int glm_5h_pct);
                void _screensaver_render_market(const MARKET_CLIENT::MarketInfo& market,
                                                int glm_5h_pct);
                /* 行情行列表 (股指/自选股/市场页共用): SONOS 切歌风格
                   中心固定列表 —— 选中项白色圆角药丸高亮滑到屏幕中心
                   (指数缓出), 邻近行暗色上下排开, 底部 n/m 计数 */
                struct QuoteRow
                {
                    char name[24];   /* UTF-8, ≤7 个 CJK */
                    char price[16];  /* 预格式化字符串 */
                    float pct;       /* 带符号百分比 */
                };
                void _screensaver_draw_quote_rows(const std::vector<QuoteRow>& rows, int selection);

                /* Guards Data_t::weather etc. across the worker task
                   and the renderer. */
                void* _data_lock = nullptr;   /* SemaphoreHandle_t, kept as
                                                 void* to keep the header
                                                 FreeRTOS-clean */
                static void _data_worker_task(void* arg);

            public:
                Launcher() = default;
                ~Launcher();

            
                /**
                 * @brief Lifecycle callbacks for derived to override
                 * 
                 */
                /* Setup App configs, called when App "install()" */
                void onSetup();

                /* Life cycle */
                void onCreate();
                // void onResume();
                void onRunning();
                // void onRunningBG();
                // void onPause();
                // void onDestroy();
        };

    }
}
