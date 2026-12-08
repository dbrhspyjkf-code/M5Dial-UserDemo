/**
 * @file launcher.cpp
 * @author Forairaaaaa
 * @brief 
 * @version 0.1
 * @date 2023-07-25
 * 
 * @copyright Copyright (c) 2023
 * 
 */
#include "launcher.h"
#include "../common_define.h"
#include "../utilities/idle_screen/idle_screen.h"
#include "../utilities/weather_client/weather_client_config.h"
#include "../utilities/ntp_sync/ntp_sync.h"
#include "../utilities/led_matrix/led_matrix.h"
#include "../utilities/glm_client/glm_client.h"
#include "../utilities/lunar_calendar/lunar_calendar.h"
#include "../utilities/agenda_client/agenda_client.h"
#include "../utilities/ha_client/ha_client.h"
#include "../app_wifi_scan/deepseek_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <ctime>
#include <cstring>
#include <cmath>
#include "esp_heap_caps.h"
#include "esp_system.h"


using namespace MOONCAKE::USER_APP;

/* Holding the physical encoder button on the home carousel this long
   reboots the device. Reads the button GPIO directly, not touch - the
   touch panel has a known intermittent I2C failure (hal_tp.hpp) that
   only clears on reboot, and when it's out, an on-screen touch button
   would be exactly as unreachable as everything else. */
static const uint32_t REBOOT_HOLD_MS = 3000;
static const int DEFAULT_SELECTED_APP = 5;  // Reachy


void Launcher::_menu_init()
{
    /* Create a menu to handle selector */
    _data.menu = new SMOOTH_MENU::Simple_Menu;
    _data.menu_render_cb = new LauncherRender_CB_t;
    _data.menu_render_cb->setCanvas(_data.hal->canvas);

    _data.menu->init(240, 240);
    _data.menu->setRenderCallback(_data.menu_render_cb);

    /* Set selector anim */
    auto cfg_selector = _data.menu->getSelector()->config();
    cfg_selector.animPath_x = LVGL::overshoot;
    cfg_selector.animPath_y = LVGL::overshoot;
    cfg_selector.animTime_x = 300;
    cfg_selector.animTime_y = 300;
    _data.menu->getSelector()->config(cfg_selector);

    /* Set menu looply */
    _data.menu->setMenuLoopMode(true);
    _data.menu->getMenu()->x = 0;
    _data.menu->getMenu()->y = 0;

    /* Push selector points into menu */
    int a = 120;
    int b = 120;
    int r = 60;
    int n = static_cast<int>(icon_list.size());
    int x;
    int y;
    for (int i = 0; i < n; i++)
    {
        x = a + r * std::cos(2 * 3.14 * i / n);
        y = b + r * std::sin(2 * 3.14 * i / n);
        _data.menu->getMenu()->addItem("", x, y, ICON_RADIUS, ICON_RADIUS);
    }

    _data.menu->goToItem(DEFAULT_SELECTED_APP);
    _data.menu->update(0, false);
}


void Launcher::_icon_list_init()
{
    for (int i = 0; i < icon_list.size(); i++)
    {
        /* Set colors */
        icon_list[i].color = icon_color_list[i];

        /* Set tags */
        icon_list[i].tag_up = icon_tag_list[i * 2];
        icon_list[i].tag_down = icon_tag_list[i * 2 + 1];

        /* Push Icon pic into sprite */
        icon_sprite_list[i].createSprite(42, 42);
        icon_sprite_list[i].pushImage(0, 0, 42, 42, icon_pic_list[i]);
    }

    /* Icon position */
    int a = 120;
    int b = 120;
    int r = 190 / 2;
    int n = static_cast<int>(icon_list.size());
    int x;
    int y;
    for (int i = 0; i < icon_list.size(); i++)
    {
        x = a + r * std::cos(2 * 3.14 * i / n);
        y = b + r * std::sin(2 * 3.14 * i / n);

        icon_list[i].x = x;
        icon_list[i].y = y;
    }
}


void Launcher::_launcher_init()
{
    _menu_init();
    _icon_list_init();
}


void Launcher::_launcher_loop()
{
    _data.menu->update(millis());
    _canvas_update();
    // delay(5);

    /* If scrolled */
    if (_data.hal->encoder.wasMoved(true))
    {
        // printf("%d\n", _data.hal->encoder.getPosition());
        if (_data.hal->encoder.getDirection() < 1)
            _data.menu->goNext();
        else 
            _data.menu->goLast();
    }

    /* If button pressed */
    if (!_data.hal->encoder.btn.read())
    {
        _data.menu->getSelector()->pressed();

        uint32_t press_start_ms = millis();

        /* Hold until button release (or the long-press reboot threshold) */
        while (!_data.hal->encoder.btn.read())
        {
            if (millis() - press_start_ms > REBOOT_HOLD_MS)
            {
                _data.hal->canvas->fillScreen(TFT_BLACK);
                _data.hal->canvas->setFont(&fonts::Font0);
                _data.hal->canvas->setTextColor(TFT_WHITE);
                _data.hal->canvas->setTextSize(2);
                _data.hal->canvas->drawCenterString("REBOOTING...", 120, 120);
                _data.hal->canvas->pushSprite(0, 0);
                delay(400);
                esp_restart();
            }

            _data.menu->update(millis());
            _canvas_update();
        }

        _data.menu->getSelector()->released();

        // /* Hold until anim finish */
        // while (!_data.menu->getSelector()->isAnimFinished())
        // {
        //     _data.menu->update(millis());
        //     _canvas_update();
        // }

        /* App open callback */
        _app_open_callback(_data.menu->getSelector()->getTargetItem());
    }

    /* If touched */
    if (_data.hal->tp.isTouched())
    {
        _data.hal->tp.update();

        // printf("%d %d\n", _data.hal->tp.getTouchPointBuffer().x, _data.hal->tp.getTouchPointBuffer().y);
        // return;

        /* Check if in the center circle (r = 50) */
        int x = _data.hal->tp.getTouchPointBuffer().x - 120;
        int y = _data.hal->tp.getTouchPointBuffer().y - 120;
        if ((x * x + y * y) > (50 * 50))
        {
            // printf("no\n");
            return;
        }
        // printf("yes\n");

        /* Call button pressed callback */
        HAL::HAL::_encoder_button_pressed_callback(nullptr, _data.hal);


        if (_data.menu->getSelector()->isAnimFinished())
        {
            /* App open callback */
            _app_open_callback(_data.menu->getSelector()->getTargetItem());

            /* Wait until released */
            while (_data.hal->tp.isTouched())
            {
                _data.menu->update(millis());
                _canvas_update();
            }
        }
    }
}


void Launcher::_screensaver_render()
{
    /* Wall clock from the SYSTEM time (NTP-synced, maintained by
       ESP32 internally) - the BM8563 RTC was observed stopping, which
       froze the on-screen clock while the UI kept running. */
    struct tm time_now;
    {
        time_t now;
        time(&now);
        localtime_r(&now, &time_now);
    }

    /* Snapshot the worker-owned data under the lock, then render from
       the copy - no std::string access races with _data_worker_task. */
    WEATHER_CLIENT::WeatherInfo weather;
    int glm_5h_pct = -1;
    std::string agenda_text;
    INDICES_CLIENT::IndicesInfo indices;
    std::vector<STOCK_CLIENT::StockItem> watchlist;
    MARKET_CLIENT::MarketInfo market;
    {
        if (xSemaphoreTake((SemaphoreHandle_t)_data_lock, pdMS_TO_TICKS(50)) == pdTRUE)
        {
            weather = _data.weather;
            glm_5h_pct = _data.glm_5h_remaining_pct;
            agenda_text = _data.agenda.ok ? _data.agenda.text : "";
            indices = _data.indices;
            watchlist = _data.watchlist;
            market = _data.market;
            xSemaphoreGive((SemaphoreHandle_t)_data_lock);
        }
        else
        {
            /* Lock busy (worker writing) - reuse nothing, render a
               neutral frame rather than blocking the UI tick. */
            weather.ok = false;
            glm_5h_pct = -1;
            agenda_text.clear();
            indices.ok = false;
            market.ok = false;
        }
    }

    /* 多页屏保 (环形 0→1→2→3→0): 旋钮切页/滚动, 每页独立渲染, 共用背景
       (0 = 时钟页, 1 = 股指页, 2 = 自选股页, 3 = 市场概览页) */
    if (_data.screensaver_page == 3)
        _screensaver_render_market(market, glm_5h_pct);
    else if (_data.screensaver_page == 2)
        _screensaver_render_watchlist(watchlist, glm_5h_pct);
    else if (_data.screensaver_page == 1)
        _screensaver_render_indices(indices, glm_5h_pct);
    else
        _screensaver_render_clock(time_now, weather, glm_5h_pct, agenda_text);
}


/* ------------------------------------------------------------------ */
/* The Clock 风格时间显示 (BALMUDA DSC01 借鉴): 细笔画七段数码管,        */
/* 米白色; 冒号两点每秒呼吸一次 (渐亮渐暗), 分钟数字瞬间切换.           */
/* ------------------------------------------------------------------ */
static const uint16_t CLOCK_DIGIT_COLOR_R = 0xEF, CLOCK_DIGIT_COLOR_G = 0xEC, CLOCK_DIGIT_COLOR_D = 0xE0;

/* 7 段数码管单个数字 (圆角笔画), w:h 约 1:2 */
static void _draw_7seg_digit(LGFX_Sprite* cv, int x, int y, int w, int h, int digit, uint16_t color)
{
    /* 段序: a=顶 b=右上 c=右下 d=底 e=左下 f=左上 g=中 */
    static const bool SEG[10][7] = {
        {1,1,1,1,1,1,0}, {0,1,1,0,0,0,0}, {1,1,0,1,1,0,1}, {1,1,1,1,0,0,1},
        {0,1,1,0,0,1,1}, {1,0,1,1,0,1,1}, {1,0,1,1,1,1,1}, {1,1,1,0,0,0,0},
        {1,1,1,1,1,1,1}, {1,1,1,0,0,1,1},
    };
    if (digit < 0 || digit > 9)
        return;
    const bool* s = SEG[digit];

    const int t = (h >= 54) ? 6 : (h >= 44 ? 5 : 4); /* 笔画厚度随字号 */
    const int half = h / 2;
    const int hl = w - t;            /* 水平段长 */
    const int vl = half - t + 2;     /* 垂直段长 */

    if (s[0]) cv->fillRoundRect(x + t/2, y,             hl, t, 3, color);           /* a */
    if (s[6]) cv->fillRoundRect(x + t/2, y + half - t/2, hl, t, 3, color);         /* g */
    if (s[3]) cv->fillRoundRect(x + t/2, y + h - t,      hl, t, 3, color);         /* d */
    if (s[5]) cv->fillRoundRect(x,           y + t - 2,   t, vl, 3, color);        /* f */
    if (s[1]) cv->fillRoundRect(x + w - t,   y + t - 2,   t, vl, 3, color);        /* b */
    if (s[4]) cv->fillRoundRect(x,           y + half + t/2 - 2, t, vl, 3, color); /* e */
    if (s[2]) cv->fillRoundRect(x + w - t,   y + half + t/2 - 2, t, vl, 3, color); /* c */
}

/* 呼吸冒号: 两点中心 (cx,y1) (cx,y2), 亮度按秒相位余弦呼吸 */
static void _draw_clock_colon(LGFX_Sprite* cv, int cx, int y1, int y2,
                              uint32_t now_ms, uint16_t bg)
{
    const float phase = (now_ms % 1000) / 1000.0f;
    /* 0→1→0 柔和脉动, 峰值在半秒处; 最低不熄灭 (0.12) 保持存在感 */
    const float b = 0.12f + 0.88f * 0.5f * (1.0f - cosf(phase * 6.2831853f));
    const uint8_t r = (uint8_t)(CLOCK_DIGIT_COLOR_R * b + ((bg >> 11) & 0x1F) * 8 * (1 - b));
    const uint8_t g = (uint8_t)(CLOCK_DIGIT_COLOR_G * b + ((bg >> 5) & 0x3F) * 4 * (1 - b));
    const uint8_t d = (uint8_t)(CLOCK_DIGIT_COLOR_D * b + (bg & 0x1F) * 8 * (1 - b));
    const uint16_t col = lgfx::color565(r, g, d);
    cv->fillCircle(cx, y1, 3, col);
    cv->fillCircle(cx, y2, 3, col);
}

/* The Clock 数字行: 4 位 7 段 + 呼吸冒号, 整体居中 (y36-96) */
static void _draw_the_clock_time(LGFX_Sprite* cv, int hour, int minute, uint32_t now_ms, uint16_t bg)
{
    const uint16_t col = lgfx::color565(CLOCK_DIGIT_COLOR_R, CLOCK_DIGIT_COLOR_G, CLOCK_DIGIT_COLOR_D);
    /* 20x40 字号 (再小一号), y46 起 */
    const int w = 20, h = 40;
    const int xs[4] = {65, 90, 130, 155};
    const int digits[4] = {hour / 10, hour % 10, minute / 10, minute % 10};
    for (int i = 0; i < 4; i++)
        _draw_7seg_digit(cv, xs[i], 46, w, h, digits[i], col);
    _draw_clock_colon(cv, 120, 57, 75, now_ms, bg);
}

/* ------------------------------------------------------------------ */
/* 多页屏保公共背景: 夜空底色 + 星点.                                   */
/* 多页共用.                                                           */
/* GLM 用量环只画在时钟页 (2026-10-14 下午需求).                       */
/* ------------------------------------------------------------------ */
void Launcher::_screensaver_draw_backdrop()
{
    const uint16_t col_bg     = lgfx::color565(0x22, 0x21, 0x30); /* 夜空底 */
    const uint16_t col_star_a = lgfx::color565(0x46, 0x52, 0x7E); /* 暗星点 */
    const uint16_t col_star_b = lgfx::color565(0x6C, 0x7F, 0xB8); /* 亮星点 */

    auto* cv = _data.hal->canvas;
    cv->fillScreen(col_bg);

    /* 星点: 呼应参考图的夜空氛围. 固定位置 (避开中央文字区, 均在
       可视圆内且不碰边缘用量环), 每秒重绘无额外开销 */
    {
        static const struct { int16_t x, y; } STARS[] = {
            /* 前两颗避开时钟页 7 段数字区 (x45-195, y36-96) */
            { 52,  30}, { 78,  24}, {168,  32}, {196,  58}, {214, 108},
            {208, 158}, {188, 196},              { 68,  212}, {222, 132},
            { 28, 106}, { 52, 132},
        };
        for (const auto& s : STARS)
            cv->drawPixel(s.x, s.y, col_star_a);
        /* 两颗亮星画小十字, 更有点缀感 */
        for (const auto& s : { STARS[3], STARS[8] })
        {
            cv->drawPixel(s.x, s.y, col_star_b);
            cv->drawPixel(s.x - 1, s.y, col_star_a);
            cv->drawPixel(s.x + 1, s.y, col_star_a);
            cv->drawPixel(s.x, s.y - 1, col_star_a);
            cv->drawPixel(s.x, s.y + 1, col_star_a);
        }
    }

}


/* 屏保第一页: 时钟 + 日期/星期农历/天气/行程提醒 */
void Launcher::_screensaver_render_clock(const struct tm& time_now,
                                         const WEATHER_CLIENT::WeatherInfo& weather,
                                         int glm_5h_pct,
                                         const std::string& agenda_text)
{
    _screensaver_draw_backdrop();

    /* GLM 5h 用量环 (仅时钟页): 从 12 点方向顺时针, 弧长 = 剩余百分比
       ×3.6°, 与 PORT A LED 阵列同语义 (满环 = 新窗口, 随用量缩减).
       无数据 (-1) 不画.
       绘制: 抗锯齿圆点沿弧线密排 (点径 3, 步距 ~1.4px) —— fillArc 的
       折线边缘有锯齿且两端硬切, 圆点密排全程平滑, 两端自然收圆 */
    if (glm_5h_pct >= 0)
    {
        auto* cv = _data.hal->canvas;
        const uint16_t fill_color = lgfx::color565(0x5A, 0x96, 0xF0); /* 行星蓝 */
        const float sweep = glm_5h_pct * 3.6f; /* 0..360°, 100% = 满环 */
        if (sweep > 0.5f)
        {
            constexpr float ORBIT = 116.5f;  /* 环带中心半径 */
            constexpr float DOT_R = 1.7f;    /* 圆点半径 (细环) */
            const float rad = 0.0174533f;
            /* 步距 ~1.0px: 相邻圆点重叠融合, 无链状感 */
            const int steps = (int)(sweep * ORBIT * rad / 1.0f) + 1;
            /* 消失方向 (2026-10-14 晚): 侵蚀前沿从 12 点 (a=0) 开始
               顺时针推进, 剩余弧 = 从前沿向后延伸到顶部.
               注意本绘制器的 a=0 就是 12 点位, 无需 -90 偏移 */
            const float start_deg = (100.0f - glm_5h_pct) * 3.6f;
            for (int i = 0; i <= steps; i++)
            {
                const float a = (start_deg + sweep * i / steps) * rad;
                cv->fillSmoothCircle(120 + (int)lroundf(sinf(a) * ORBIT),
                                     120 - (int)lroundf(cosf(a) * ORBIT),
                                     (int)DOT_R, fill_color);
            }
        }
    }

    char time_buf[8];
    snprintf(time_buf, sizeof(time_buf), "%02d:%02d", time_now.tm_hour, time_now.tm_min);

    static const char* WEEKDAY_NAMES[7] = { "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六" };
    char date_buf[32];
    snprintf(date_buf, sizeof(date_buf), "%04d-%02d-%02d",
             time_now.tm_year + 1900, time_now.tm_mon + 1, time_now.tm_mday);
    const char* weekday_buf = WEEKDAY_NAMES[time_now.tm_wday % 7];

    /* 农历日期: 离线公历→农历转换 (1900-2099, 表数据已与 lunardate
       库全量交叉验证); 失败则置空串不渲染该行 */
    char lunar_buf[32] = { 0 };
    {
        LUNAR_CALENDAR::LunarDate lunar;
        if (LUNAR_CALENDAR::solar_to_lunar(time_now.tm_year + 1900, time_now.tm_mon + 1,
                                          time_now.tm_mday, &lunar))
        {
            snprintf(lunar_buf, sizeof(lunar_buf), "农历%s%s",
                     LUNAR_CALENDAR::lunar_month_name(lunar.month, lunar.leap),
                     LUNAR_CALENDAR::lunar_day_name(lunar.day));
        }
    }

    /* 时钟页配色 (背景/星点/邮件图标/用量环在公共 backdrop): 行级
       分配 —— 时间青、日期柔白、星期蓝、农历蓝紫、温度青、湿度紫、
       次要信息暗灰紫 */
    const uint16_t col_date    = lgfx::color565(0xD3, 0xD6, 0xE6); /* 柔白 */
    const uint16_t col_weekday = lgfx::color565(0x5A, 0x96, 0xF0); /* 行星蓝 */
    const uint16_t col_lunar   = lgfx::color565(0x8B, 0x87, 0xF0); /* 行星蓝紫 */
    const uint16_t col_temp    = lgfx::color565(0x8A, 0xE0, 0xF7); /* 行星青 */
    const uint16_t col_humid   = lgfx::color565(0xAA, 0x87, 0xEF); /* 行星紫 */
    const uint16_t col_dim     = lgfx::color565(0x9F, 0xA3, 0xC8); /* 次要信息 */

    /* Whichever app was last open (Sonos, Timer, etc.) may have left a
       large CJK font set on this shared canvas and never reset it (only
       textSize gets reset in each app's onDestroy(), not font) - explicitly
       set the default font here instead of relying on inherited state, or
       the very first screensaver render after closing such an app comes
       out oversized until this function's own later setFont() calls
       incidentally correct it on the next second's refresh. */
    /* The Clock 风格时间 (2026-10-14 晚): 7 段数码管 + 呼吸冒号,
       分钟数字瞬间切换 */
    (void)time_buf;
    _draw_the_clock_time(_data.hal->canvas, time_now.tm_hour, time_now.tm_min,
                         millis(), lgfx::color565(0x22, 0x21, 0x30));

    /* 日期 (2026-10-14 下午需求): 时间小一号 (Font0 x3, 24px 高),
       日期大一号 (efontCN_24 = GUI_FONT_CN_BIG, 24px), y=80-104,
       与下方 16px 信息行 (112/140/168) 保持节奏 */
    _data.hal->canvas->setFont(GUI_FONT_CN_BIG);
    _data.hal->canvas->setTextSize(1);
    _data.hal->canvas->setTextColor(col_date);
    _data.hal->canvas->drawCenterString(date_buf, 120, 92);

    /* 星期农历/天气/行程提醒 三行统一 efontCN_16_b 同一字体同一字号,
       行距 28px (y = 112/140/168). efont 是 Biwidth 字型: CJK 16px
       而 ASCII 字形约 10px 高, 这是字型自身的比例, 同字体同基线 */
    _data.hal->canvas->setFont(GUI_FONT_CN_SMALL);
    _data.hal->canvas->setTextSize(1);

    /* 星期 (中文) 与农历合并同一行: "星期二 农历九月初四",
       星期蓝色 + 农历蓝紫双色拼行 (与天气行的双色风格一致) */
    {
        const int gap = 8;
        const int w_week = _data.hal->canvas->textWidth(weekday_buf);
        const int w_lunar = lunar_buf[0] != '\0' ? _data.hal->canvas->textWidth(lunar_buf) : 0;
        const int total = w_week + (w_lunar > 0 ? gap + w_lunar : 0);
        const int x0 = 120 - total / 2;
        _data.hal->canvas->setTextColor(col_weekday);
        _data.hal->canvas->drawString(weekday_buf, x0, 126);
        if (w_lunar > 0)
        {
            _data.hal->canvas->setTextColor(col_lunar);
            _data.hal->canvas->drawString(lunar_buf, x0 + w_week + gap, 126);
        }
    }

    /* 天气行: 只保留温度与湿度 (城市/天气现象/体感温度已按需求移除),
       温度前加 "温度" 标签. 同一行内双色: 温度青色、湿度紫色, 手动
       定位拼成一行; 温度值去掉尾部 ".0" 让行更紧凑. 湿度 payload
       不带 %, 这里补上. 与其他信息行同字体 (efontCN_16_b) 同行距 */
    {
        auto* cv = _data.hal->canvas;
        cv->setFont(GUI_FONT_CN_SMALL);
        cv->setTextSize(1);

        std::string temp_str = weather.ok ? weather.temp_c : "";
        if (temp_str.size() >= 2 && temp_str.compare(temp_str.size() - 2, 2, ".0") == 0)
            temp_str.resize(temp_str.size() - 2);
        char temp_buf[24];
        snprintf(temp_buf, sizeof(temp_buf), "温度 %s°C",
                 temp_str.empty() ? "--" : temp_str.c_str());

        char hum_buf[32];
        snprintf(hum_buf, sizeof(hum_buf), "湿度 %s%%",
                 (weather.ok && !weather.humidity.empty()) ? weather.humidity.c_str() : "--");

        const int gap = 10;
        const int w_temp = cv->textWidth(temp_buf);
        const int w_hum = cv->textWidth(hum_buf);
        const int x0 = 120 - (w_temp + gap + w_hum) / 2;
        cv->setTextColor(col_temp);
        cv->drawString(temp_buf, x0, 150);
        cv->setTextColor(col_humid);
        cv->drawString(hum_buf, x0 + w_temp + gap, 150);
    }

    /* 行程/提醒行 (Apple 日历+提醒, hermes /agenda): 替代原 "5H:xx%"
       文本行. 文本可能较长, 按 166px 截断后补 "..." (底部弦宽限制,
       加上省略号总宽 ≤ 190px), UTF-8 按完整字符回退; 无事项 (空串)
       不绘制该行 */
    if (!agenda_text.empty())
    {
        char disp_buf[96];
        snprintf(disp_buf, sizeof(disp_buf), "%s", agenda_text.c_str());
        if (_data.hal->canvas->textWidth(disp_buf) > 172)
        {
            int len = strlen(disp_buf);
            while (len > 4 && _data.hal->canvas->textWidth(disp_buf) > 148)
            {
                do { len--; } while (len > 0 && (disp_buf[len] & 0xC0) == 0x80);
                disp_buf[len] = '\0';
            }
            snprintf(disp_buf + len, sizeof(disp_buf) - len, "...");
        }
        _data.hal->canvas->setTextColor(col_dim);
        _data.hal->canvas->drawCenterString(disp_buf, 120, 174);
    }

    /* 音量 HUD (时钟页旋钮 = HomePod 音量, 2026-11-12): 日程行以下的
       空白区底部居中, 最后一次旋钮动作后显示 1.2s, 到期由 tick 重渲染
       擦除. ha_volume < 0 = 还没有 HA 取回的有效值 (取值中/失败).
       静音时标注 MUTED (下旋不解除静音, 只显示 VOL 会误导). */
    if (_data.volume_hud_visible)
    {
        float volume;
        bool muted;
        if (xSemaphoreTake((SemaphoreHandle_t)_data_lock, pdMS_TO_TICKS(20)) == pdTRUE)
        {
            volume = _data.ha_volume;
            muted = _data.ha_muted;
            xSemaphoreGive((SemaphoreHandle_t)_data_lock);
        }
        else
        {
            volume = -1.0f;
            muted = false;
        }
        char hud_buf[16];
        if (volume < 0.0f)
            snprintf(hud_buf, sizeof(hud_buf), "VOL --");
        else if (muted)
            snprintf(hud_buf, sizeof(hud_buf), "MUTED %d%%", (int)lroundf(volume * 100.0f));
        else
            snprintf(hud_buf, sizeof(hud_buf), "VOL %d%%", (int)lroundf(volume * 100.0f));
        _data.hal->canvas->setFont(GUI_FONT_CN_SMALL);
        _data.hal->canvas->setTextSize(1);
        _data.hal->canvas->setTextColor(col_temp); /* 行星青, 与温度行同色 */
        _data.hal->canvas->drawCenterString(hud_buf, 120, 206);
    }

    _data.hal->canvas->pushSprite(0, 0);
}


/* ------------------------------------------------------------------ */
/* 行情行列表 (股指/自选股/市场页共用): SONOS 切歌风格中心固定列表. */
/* 选中项白色圆角药丸高亮, 旋钮选择时整列表指数缓出滑移到屏幕中心 */
/* (每帧 0.35, 由调用方连续重绘驱动), 邻近行暗色居中, 底部 n/m 计数 */
/* ------------------------------------------------------------------ */
void Launcher::_screensaver_draw_quote_rows(const std::vector<QuoteRow>& rows, int selection)
{
    const uint16_t col_dim      = lgfx::color565(0x9F, 0xA3, 0xC8); /* 次要信息 */
    const uint16_t col_side     = lgfx::color565(0x6A, 0x6E, 0x92); /* 邻近行名称 */
    const uint16_t col_up       = lgfx::color565(0xE8, 0x70, 0x70); /* 涨-红 */
    const uint16_t col_down     = lgfx::color565(0x4D, 0xB6, 0x88); /* 跌-绿 */
    const uint16_t col_pill_up  = lgfx::color565(0xC6, 0x2F, 0x2F); /* 药丸内涨 (深红) */
    const uint16_t col_pill_dn  = lgfx::color565(0x0E, 0x8A, 0x59); /* 药丸内跌 (深绿) */

    auto* cv = _data.hal->canvas;
    /* 与时钟页同理: 上一个 app 可能在共享 canvas 上遗留 CJK 字体和
       放大的 textSize, 这里显式重置 */
    cv->setFont(GUI_FONT_CN_SMALL);
    cv->setTextSize(1);

    const int count = (int)rows.size();
    if (count == 0)
    {
        cv->setTextColor(col_dim);
        cv->drawCenterString("行情暂不可用", 120, 112);
        cv->pushSprite(0, 0);
        return;
    }
    if (selection < 0)
        selection = 0;
    if (selection > count - 1)
        selection = count - 1;

    /* 缓动 (SONOS 同款指数缓出): pos < 0 = 首次/切页, 直接吸附 */
    if (_data.screensaver_list_pos < 0.0f)
        _data.screensaver_list_pos = (float)selection;
    const float target = (float)selection;
    const float diff = target - _data.screensaver_list_pos;
    if (diff > 0.01f || diff < -0.01f)
        _data.screensaver_list_pos += diff * 0.35f;
    else
        _data.screensaver_list_pos = target;
    const float pos = _data.screensaver_list_pos;

    const int pitch = 36;   /* 行距 */
    const int cy = 120;     /* 中心固定 */

    const int first = (int)floorf(pos) - 2;
    const int last = (int)ceilf(pos) + 2;

    for (int i = first; i <= last; i++)
    {
        if (i < 0 || i > count - 1)
            continue;
        const int row_cy = cy + (int)lroundf(((float)i - pos) * pitch);

        char pct_buf[12];
        snprintf(pct_buf, sizeof(pct_buf), "%+.2f%%", rows[i].pct);
        const int w_pct = cv->textWidth(pct_buf);

        if (i == selection)
        {
            /* 药丸行: 白底黑字, 药丸随行滑移; 名称/价格黑, 涨跌幅深红/绿
               (白底上普通红绿太浅) */
            cv->fillSmoothRoundRect(16, row_cy - 16, 208, 32, 8, TFT_WHITE);

            const int x_pct = 214 - w_pct;
            const int w_price = cv->textWidth(rows[i].price);
            const int x_price = x_pct - 8 - w_price;

            /* 名称超长时按 UTF-8 截断 (留 ".."), 不与价格重叠 */
            char name_buf[28];
            snprintf(name_buf, sizeof(name_buf), "%s", rows[i].name);
            const int max_name_w = x_price - 8 - 22;
            if (cv->textWidth(name_buf) > max_name_w && max_name_w > 32)
            {
                int len = strlen(name_buf);
                while (len > 4 && cv->textWidth(name_buf) > max_name_w - 16)
                {
                    do { len--; } while (len > 0 && (name_buf[len] & 0xC0) == 0x80);
                    name_buf[len] = '\0';
                }
                snprintf(name_buf + len, sizeof(name_buf) - len, "..");
            }

            cv->setTextColor(TFT_BLACK);
            cv->drawString(name_buf, 22, row_cy - 8);
            cv->drawString(rows[i].price, x_price, row_cy - 8);
            cv->setTextColor(rows[i].pct > 0.005f ? col_pill_up
                                                  : (rows[i].pct < -0.005f ? col_pill_dn : TFT_BLACK));
            cv->drawString(pct_buf, x_pct, row_cy - 8);
        }
        else if (row_cy > 30 && row_cy < 210)
        {
            /* 邻近行: 名称 + 涨跌幅 居中排, 暗色 */
            const int w_name = cv->textWidth(rows[i].name);
            const int total = w_name + 8 + w_pct;
            const int x0 = 120 - total / 2;
            cv->setTextColor(col_side);
            cv->drawString(rows[i].name, x0, row_cy - 8);
            cv->setTextColor(rows[i].pct > 0.005f ? col_up
                                                  : (rows[i].pct < -0.005f ? col_down : col_side));
            cv->drawString(pct_buf, x0 + w_name + 8, row_cy - 8);
        }
    }

    /* 底部计数 n/m (SONOS 队列同款信息) */
    char cnt_buf[24];
    snprintf(cnt_buf, sizeof(cnt_buf), "%d/%d", selection + 1, count);
    cv->setTextColor(col_dim);
    cv->drawCenterString(cnt_buf, 120, 208);

    cv->pushSprite(0, 0);
}


/* 屏保股指页: 上证/深成/创业板/科创50/道琼斯/纳斯达克/恒生 */
void Launcher::_screensaver_render_indices(const INDICES_CLIENT::IndicesInfo& indices,
                                           int glm_5h_pct)
{
    _screensaver_draw_backdrop();

    std::vector<QuoteRow> rows;
    if (indices.ok)
    {
        rows.reserve(indices.items.size());
        for (const auto& it : indices.items)
        {
            QuoteRow r = {};
            snprintf(r.name, sizeof(r.name), "%s", it.name.c_str());
            snprintf(r.price, sizeof(r.price), "%s", it.price.c_str());
            r.pct = it.pct;
            rows.push_back(r);
        }
    }
    _screensaver_draw_quote_rows(rows, _data.screensaver_list_selection);
}


/* 屏保自选股页 (第三页): hermes /api/stocks/portfolio */
void Launcher::_screensaver_render_watchlist(const std::vector<STOCK_CLIENT::StockItem>& watchlist,
                                             int glm_5h_pct)
{
    _screensaver_draw_backdrop();

    std::vector<QuoteRow> rows;
    if (!watchlist.empty())
    {
        rows.reserve(watchlist.size());
        for (const auto& it : watchlist)
        {
            QuoteRow r = {};
            snprintf(r.name, sizeof(r.name), "%s", it.name.c_str());
            snprintf(r.price, sizeof(r.price), "%.2f", it.price);
            /* 去尾零: 199.10→199.1, 735.00→735 (与指数页风格一致) */
            char* dot = strchr(r.price, '.');
            if (dot != nullptr)
            {
                char* end = r.price + strlen(r.price);
                while (end > dot && end[-1] == '0')
                    *--end = '\0';
                if (end[-1] == '.')
                    *--end = '\0';
            }
            r.pct = it.chg;
            rows.push_back(r);
        }
    }
    _screensaver_draw_quote_rows(rows, _data.screensaver_list_selection);
}


/* 屏保市场概览页 (第四页): 比特币/黄金/美元人民币/布伦特原油 */
void Launcher::_screensaver_render_market(const MARKET_CLIENT::MarketInfo& market,
                                          int glm_5h_pct)
{
    _screensaver_draw_backdrop();

    std::vector<QuoteRow> rows;
    if (market.ok)
    {
        rows.reserve(market.items.size());
        for (const auto& it : market.items)
        {
            QuoteRow r = {};
            snprintf(r.name, sizeof(r.name), "%s", it.name.c_str());
            snprintf(r.price, sizeof(r.price), "%s", it.value.c_str());
            r.pct = it.chg;
            rows.push_back(r);
        }
    }
    /* 同 SONOS 风格列表 (4 项也可旋钮选择); 复用行情行渲染器 */
    _screensaver_draw_quote_rows(rows, _data.screensaver_list_selection);
}



/* A 股交易时段: 周一至周五 9:30-11:30 / 13:00-15:00 (本地时间,
   NTP 同步). 节假日不判 - 届时价格不变, 只是多几次轻量轮询, 无害 */
static bool _in_trading_hours(const struct tm& t)
{
    if (t.tm_wday == 0 || t.tm_wday == 6)
        return false;
    const int hm = t.tm_hour * 60 + t.tm_min;
    return (hm >= 570 && hm <= 690) || (hm >= 780 && hm <= 900);
}


void Launcher::_screensaver_tick()
{
    if (!_data.screensaver_initialized)
    {
        _data.screensaver_last_activity_ms = millis();
        _data.screensaver_last_encoder_count = _data.hal->encoder.getCount();
        _data.screensaver_initialized = true;
    }

    /* 自选股页快速行情需求 (2026-10-14): 交易时段且屏保停留在自选股页
       时置位, worker 每 2s 只刷价格; 其余情况 (别的页/非交易时段/
       已退出屏保) 清零 */
    if (_data.screensaver_on && _data.screensaver_page == 2)
    {
        struct tm t;
        time_t n;
        time(&n);
        localtime_r(&n, &t);
        _data.want_fast_quotes = _in_trading_hours(t);
    }
    else
    {
        _data.want_fast_quotes = false;
    }

    bool touched = _data.hal->tp.isTouched();
    if (touched)
    {
        /* TP_FT3267::isTouched() is a bare I2C register read with no
           error checking (hal_tp.hpp) - an occasional bus glitch can
           report a phantom touch for a single poll, and this function
           gets polled at very high frequency while idle. A real finger
           touch holds for far longer than one poll, so require it to
           still read true after a short delay before trusting it,
           instead of waking/dismissing the screensaver on one noisy
           read (this was observed live: screensaver dismissed after
           only ~31s idle with nobody touching the device). */
        delay(20);
        touched = _data.hal->tp.isTouched();
    }

    /* Read the raw count directly (no side effects) instead of
       wasMoved(), which the carousel's own scroll logic already
       consumes in _launcher_loop() - calling it here too would eat
       rotation before the carousel sees it. */
    int64_t current_count = _data.hal->encoder.getCount();
    bool encoder_moved = (current_count != _data.screensaver_last_encoder_count);
    const int64_t prev_encoder_count = _data.screensaver_last_encoder_count;
    _data.screensaver_last_encoder_count = current_count;

    bool button_pressed = !_data.hal->encoder.btn.read();

    bool activity = touched || encoder_moved || button_pressed;

    if (_data.screensaver_on)
    {
        /* 多页屏保交互 (2026-10-14 下午需求):
           - 触摸左右滑动: 切换屏保页 (环形 0→1→2→3→0)
           - 旋钮: 列表页 (股指/自选股/市场) 内选择行, SONOS 切歌
             风格缓动滑到屏幕中心; 时钟页旋钮无操作
           - 按钮: 退出屏保回主菜单 (等松开再退)
           - 点按/轻触: 无操作 */

        /* 列表页 (1=股指, 2=自选股, 3=市场) 的行数, 加锁读取 */
        auto list_page_count = [this](int page) -> int {
            int count = 0;
            if (xSemaphoreTake((SemaphoreHandle_t)_data_lock, pdMS_TO_TICKS(50)) == pdTRUE)
            {
                if (page == 1)
                    count = _data.indices.ok ? (int)_data.indices.items.size() : 0;
                else if (page == 2)
                    count = (_data.watchlist_ok && !_data.watchlist.empty())
                                ? (int)_data.watchlist.size() : 0;
                else if (page == 3)
                    count = _data.market.ok ? (int)_data.market.items.size() : 0;
                else if (page == 4)
                    count = 4; /* BALMUDA 页: 固定布局, 无滚动 */
                xSemaphoreGive((SemaphoreHandle_t)_data_lock);
            }
            return count;
        };

        if (encoder_moved)
        {
            /* 编码器 1 挡 = 2 个计数 (hal 回调用 getCount()/2 换算同源);
               主循环轮询极快, 一挡的 +2 会被拆成多次 +1 - 必须累加到
               整挡才动作, 否则一挡连切两行 (2026-10-14 实测) */
            _data.screensaver_encoder_pending += (int)(current_count - prev_encoder_count);
            const int steps = _data.screensaver_encoder_pending / 2;
            _data.screensaver_encoder_pending -= steps * 2;
            if (steps != 0 && _data.screensaver_page == 0)
            {
                /* 时钟页旋钮 = HomePod 音量 (2026-11-12 需求). 语义照抄
                   AppSonos::_handle_encoder: 0.05/挡夹 [0,1], HUD 1.2s;
                   网络 (取值/推送) 一律由 _data_worker_task 做, 这里只动
                   信箱标志. */
                _data.hal->buzz.tone(steps > 0 ? 6000 : 7000, 20);

                float volume;
                bool fetched_ok;
                if (xSemaphoreTake((SemaphoreHandle_t)_data_lock, pdMS_TO_TICKS(50)) == pdTRUE)
                {
                    fetched_ok = _data.ha_volume >= 0.0f;
                    volume = _data.ha_volume;
                    xSemaphoreGive((SemaphoreHandle_t)_data_lock);
                }
                else
                {
                    fetched_ok = false;
                    volume = -1.0f;
                }

                if (!fetched_ok)
                {
                    /* 还没有有效音量值: 让 worker 去取 (进入屏保时已预取,
                       这里兜底失败重试, 2s 冷却防弱网连续重试), HUD 显示
                       VOL …, 旋钮本身不动数值 */
                    if (millis() - _data.volume_last_step_ms > 2000)
                    {
                        _data.volume_fetch_pending = true;
                        _data.volume_last_step_ms = millis();
                    }
                    _data.volume_hud_visible = true;
                    _data.volume_hud_until_ms = millis() + 1200;
                    _screensaver_render();
                    _data.screensaver_last_render_ms = millis();
                }
                else
                {
                    volume += 0.05f * steps;
                    if (volume < 0.0f)
                        volume = 0.0f;
                    if (volume > 1.0f)
                        volume = 1.0f;

                    if (xSemaphoreTake((SemaphoreHandle_t)_data_lock, pdMS_TO_TICKS(50)) == pdTRUE)
                    {
                        _data.ha_volume = volume;
                        _data.volume_push_value = volume;
                        /* 上旋意图置位, 推送后由 worker 清除 (与 AppSonos
                           相同: 静音时上旋要解除静音, 下旋不动) */
                        if (steps > 0)
                            _data.volume_up_intent = true;
                        _data.volume_push_pending = true;
                        xSemaphoreGive((SemaphoreHandle_t)_data_lock);
                    }
                    _data.volume_last_step_ms = millis();
                    _data.volume_hud_visible = true;
                    _data.volume_hud_until_ms = millis() + 1200;
                    _screensaver_render();
                    _data.screensaver_last_render_ms = millis();
                }
            }
            else if (steps != 0 && _data.screensaver_page != 0)
            {
                /* 旋钮滴答声 (与主菜单同款 6000/7000Hz 20ms): hal 的
                   _encoder_moved_callback 只在 carousel 的 wasMoved()
                   轮询里触发, 屏保期间不跑 carousel, 需在这里补 */
                _data.hal->buzz.tone(steps > 0 ? 6000 : 7000, 20);

                /* 列表页: 旋钮 = 上下选择行 (SONOS 风格中心固定列表),
                   夹在 [0, count-1] */
                const int count = list_page_count(_data.screensaver_page);
                if (count > 0)
                {
                    int sel = _data.screensaver_list_selection + steps;
                    if (sel < 0)
                        sel = 0;
                    if (sel > count - 1)
                        sel = count - 1;
                    _data.screensaver_list_selection = sel;

                    /* SONOS 式缓动: 连续重绘直至列表滑到选中项中心
                       (渲染器内指数缓出, 每帧 0.35; 上限 12 帧) */
                    for (int i = 0; i < 12; i++)
                    {
                        _screensaver_render();
                        if (std::fabs(_data.screensaver_list_pos - (float)sel) < 0.02f)
                            break;
                        delay(30);
                    }
                    _data.screensaver_last_render_ms = millis();
                }
            }
        }
        else if (button_pressed)
        {
            while (!_data.hal->encoder.btn.read())
                delay(5);
            /* 手指还按在屏上时退出, 等松开再交还输入, 防止 carousel
               的触摸逻辑误开 app */
            while (_data.hal->tp.isTouched())
            {
                _data.hal->tp.update();
                delay(5);
            }

            _data.screensaver_on = false;
            _data.screensaver_page = 0;         /* 下次进入回到时钟页 */
            _data.screensaver_list_selection = 0;
            _data.screensaver_list_pos = -1.0f;
            _data.volume_hud_visible = false;   /* 音量 HUD 不带入下次屏保 */
            _data.want_fast_quotes = false;
            _data.watchlist_refresh_now = false;
            _data.screensaver_last_activity_ms = millis();
            /* LED 灯阵: 退出待机, 时钟显示交还 (未读邮件优先级更高) */
            LED_MATRIX::set_screensaver(false);
            return;
        }
        else if (touched)
        {
            /* 触摸: 左右滑动切页 (点按/竖滑无操作). 记录起点, 等松开
               (阻塞等待, 屏保期无其他 UI), 水平位移 ≥50px 且显著大于
               竖向位移才认定为滑动 */
            _data.hal->tp.update();
            const auto p0 = _data.hal->tp.getTouchPointBuffer();
            const int start_x = p0.x;
            const int start_y = p0.y;
            int last_x = start_x, last_y = start_y;
            while (_data.hal->tp.isTouched())
            {
                _data.hal->tp.update();
                const auto p = _data.hal->tp.getTouchPointBuffer();
                last_x = p.x;
                last_y = p.y;
                delay(5);
            }
            const int dx = last_x - start_x;
            const int dy = last_y - start_y;
            if (dx <= -50 || dx >= 50)
            {
                if (std::abs(dx) > std::abs(dy) * 3 / 2)
                {
                    const int prev_page = _data.screensaver_page;
                    const int dir = (dx < 0) ? 1 : -1;   /* 左滑 → 下一页 */
                    _data.screensaver_page =
                        (_data.screensaver_page + dir + _data.SCREENSAVER_PAGES) %
                        _data.SCREENSAVER_PAGES;
                    _data.screensaver_list_pos = -1.0f; /* 切页列表直接吸附 */
                    _screensaver_render();
                    _data.screensaver_last_render_ms = millis();

                    /* 刚进入自选股页: 立即拉一次最新列表+行情 */
                    if (_data.screensaver_page == 2 && prev_page != 2)
                        _data.watchlist_refresh_now = true;
                }
            }
        }

        /* 音量 HUD 到期: 清标志后重渲染一次, 整页重绘自然盖掉 HUD 文本 */
        if (_data.volume_hud_visible && millis() > _data.volume_hud_until_ms)
        {
            _data.volume_hud_visible = false;
            if (_data.screensaver_page == 0)
            {
                _screensaver_render();
                _data.screensaver_last_render_ms = millis();
            }
        }

        /* The Clock 呼吸冒号: 时钟页以 25Hz 用专用小 sprite (20x48)
           局部推屏, 开销极小; 分钟数字切换由每秒整帧渲染完成 */
        static uint32_t s_last_colon_ms = 0;
        if (_data.screensaver_page == 0 && millis() - s_last_colon_ms >= 40)
        {
            s_last_colon_ms = millis();
            /* 独立 sprite 必须经构造函数挂到显示设备, 否则 pushSprite
               解引用空 _parent 直接 LoadProhibited (2026-10-14 实测);
               函数局部 static 首次执行时动态初始化, 此时 HAL 已就绪 */
            static LGFX_Sprite colon_sprite(_data.hal->canvas->getParent());
            static bool colon_ready = false;
            if (!colon_ready)
            {
                colon_sprite.createSprite(20, 32);
                colon_ready = true;
            }
            const uint16_t bg = lgfx::color565(0x22, 0x21, 0x30);
            colon_sprite.fillScreen(bg);
            _draw_clock_colon(&colon_sprite, 10, 7, 25, millis(), bg);
            colon_sprite.pushSprite(110, 50);
        }

        /* Refresh the displayed page once a second while idle */
        if (millis() - _data.screensaver_last_render_ms >= 1000)
        {
            _screensaver_render();
            _data.screensaver_last_render_ms = millis();
        }
        return;
    }

    if (activity)
    {
        _data.screensaver_last_activity_ms = millis();
        return;
    }

    if (millis() - _data.screensaver_last_activity_ms > 30000)
    {
        _data.screensaver_on = true;
        _data.screensaver_started_ms = millis();
        /* LED 灯阵: 进入待机, 待机信息轮播 */
        LED_MATRIX::set_screensaver(true);
        /* Ask the data worker for an immediate poll (non-blocking -
           see Data_t::weather). */
        _data.force_poll = true;
        /* 顺带预取 HomePod 音量: 用户随后旋钮调音量时首挡就有真实值
           (worker 在时钟页旋钮分支之外也会处理该标志) */
        _data.volume_fetch_pending = true;
        _screensaver_render();
        _data.screensaver_last_render_ms = millis();
    }
}


void Launcher::_app_open_callback(uint8_t selectedNum)
{
    _log("selected %d", selectedNum);

    /* If not in icon list */
    if (selectedNum >= icon_list.size())
    {
        return;
    }


    uint32_t theme_color = icon_list[selectedNum].color;


    /* Play app open anim */
    for (int i = 0; i < 10; i++)
    {
        _data.hal->canvas->fillSmoothCircle(icon_list[selectedNum].x, icon_list[selectedNum].y, i * 24, theme_color);
        _canvas_update();
    }

    

    // /* ----------------------- Simple test ----------------------- */
    // std::array<GUI_Base*, ICON_NUM> gui_list;
    // gui_list[0] = new GUI_Base;
    // gui_list[1] = new GUI_Base;
    // gui_list[2] = new GUI_Base;
    // gui_list[3] = new GUI_Base;
    // gui_list[4] = new GUI_Base;
    // gui_list[5] = new GUI_Base;
    // gui_list[6] = new GUI_Base;
    // gui_list[7] = new GUI_Base;

    // /* Open app */
    // gui_list[selectedNum]->setThemeColor(icon_list[selectedNum].color);
    // gui_list[selectedNum]->init(_data.hal->canvas, &icon_sprite_list[selectedNum]);
    // while (1)
    // {
    //     if (_data.hal->encoder.btn.pressed())
    //     {
    //         /* Hold until button release */
    //         while (!_data.hal->encoder.btn.read());
    //         break;
    //     }
    // }
    // /* ----------------------- Simple test ----------------------- */






    // /* ----------------------- Simple app test ----------------------- */
    // std::array<MOONCAKE::APP_BASE*, ICON_NUM> app_list;
    // app_list[0] = new MOONCAKE::USER_APP::LCD_Test;
    // app_list[1] = new MOONCAKE::USER_APP::RTC_Test;
    // app_list[2] = new MOONCAKE::USER_APP::RFID_Test;
    // app_list[3] = new MOONCAKE::USER_APP::Set_Brightness;
    // app_list[4] = new MOONCAKE::USER_APP::WiFi_Scan;
    // app_list[5] = new MOONCAKE::APP_BASE;
    // app_list[6] = new MOONCAKE::APP_BASE;
    // app_list[7] = new MOONCAKE::USER_APP::VideoShit;

    // if (app_list[selectedNum]->getGui() != nullptr)
    // {
    //     app_list[selectedNum]->getGui()->setThemeColor(icon_list[selectedNum].color);
    //     app_list[selectedNum]->getGui()->init(_data.hal->canvas, &icon_sprite_list[selectedNum]);

    //     _simple_app_manager(app_list[selectedNum]);
    // }

    // /* Free */
    // for (auto& i : app_list)
    // {
    //     delete i;
    // }
    // /* ----------------------- Simple app test ----------------------- */




    /* Memery leak check */
    size_t mem_before_open = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    _log("free mem: %d", mem_before_open);



    MOONCAKE::APP_BASE* app_ptr = nullptr;

    /* Create app */
    switch (selectedNum)
    {
        case 0:
            app_ptr = new MOONCAKE::USER_APP::LCD_Test;
            break;
        case 1:
            app_ptr = new MOONCAKE::USER_APP::RTC_Test;
            break;
        case 2:
            app_ptr = new MOONCAKE::USER_APP::RFID_Test;
            break;
        case 3:
            app_ptr = new MOONCAKE::USER_APP::Set_Brightness;
            break;
        case 4:
            app_ptr = new MOONCAKE::USER_APP::WiFi_Scan;
            break;
        case 5:
            app_ptr = new MOONCAKE::USER_APP::AppReachy;
            break;
        case 6:
            app_ptr = new MOONCAKE::USER_APP::MoreMenu;
            break;
        case 7:
            app_ptr = new MOONCAKE::USER_APP::AppTimer;
            break;
        case 8:
            // One entry for both speakers: the app's dial flips Sonos/HomePod.
            app_ptr = new MOONCAKE::USER_APP::AppSonos;
            break;
        default:
            break;
    };

    /* If app created */
    if (app_ptr != nullptr)
    {
        /* Init if gui module exsit */
        if (app_ptr->getGui() != nullptr)
        {
            app_ptr->getGui()->setThemeColor(icon_list[selectedNum].color);
            app_ptr->getGui()->init(_data.hal->canvas, &icon_sprite_list[selectedNum]);
        }

        /* Run app */
        _simple_app_manager(app_ptr, selectedNum == 5);
        
        /* Free app */
        delete app_ptr;
    }



    /* Memery leak check */
    _log_mem();
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < mem_before_open)
    {
        _log_e("memory leak: %d", mem_before_open - heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    
    

    /* Play app close anim */
    for (int i = 10; i > 1; i--)
    {
        _data.menu->update(millis());
        _data.hal->canvas->fillSmoothCircle(icon_list[selectedNum].x, icon_list[selectedNum].y, i * 24, theme_color);
        _canvas_update();
    }
}


void Launcher::_simple_app_manager(MOONCAKE::APP_BASE* app, bool suppress_idle_screen)
{
    app->setUserData((void*)_data.hal);
    app->onSetup();
    app->onCreate();
    while (1)
    {
        /* Apps never dim: only the home screen and the screensaver lower
           the backlight after 2 idle minutes. Activity is still recorded so
           the timer restarts when the app closes. */
        if (suppress_idle_screen || !IDLE_SCREEN::tick(_data.hal, false))
        {
            app->onRunning();
        }
        if (app->isGoingDestroy())
        {
            app->resetGoingDestroyFlag();
            app->onDestroy();
            break;
        }

        // if (_data.hal->encoder.btn.pressed())
        // {
        //     /* Hold until button release */
        //     while (!_data.hal->encoder.btn.read());
        //     break;
        // }
    }
}


Launcher::~Launcher()
{
    delete _data.menu;
    delete _data.menu_render_cb;
}


void Launcher::onSetup()
{
    setAppName("Launcher");
    setAllowBgRunning(false);

    /* Init with default value */
    LAUNCHER::Data_t default_data;
    _data = default_data;

    _data.hal = (HAL::HAL*)getUserData();
}


/* Static stack/TCB/mutex for _data_worker_task: on no-PSRAM ESP32-S3,
   by the time Launcher::onCreate() runs (after 115KB canvas + album-art
   staging + WiFi/lwIP/MQTT/RC522/LED_MATRIX), dynamic heap is fragmented
   enough that an 8KB contiguous xTaskCreate allocation intermittently
   fails silently (observed 2026-12-08 via JTAG: data_worker absent,
   screensaver weather/agenda/indices/market/GLM all permanently dead).
   Reserving the permanent worker in .bss costs zero net RAM and makes
   startup 100% deterministic (same fix as utilities/lyrics). */
static constexpr uint32_t DATA_WORKER_STACK_BYTES = 8192;
static StaticSemaphore_t s_data_lock_buf;
static StackType_t s_data_worker_stack[DATA_WORKER_STACK_BYTES];
static StaticTask_t s_data_worker_tcb;

/* Life cycle */
void Launcher::onCreate()
{
    _log("onCreate");
    
    _launcher_init();
    _data.menu->getSelector()->reset(millis());

    /* Start the background data worker (weather etc). See
       Data_t::weather for why this must NOT run on the launcher task. */
    _data_lock = xSemaphoreCreateMutexStatic(&s_data_lock_buf);
    if (_data_lock == nullptr)
    {
        ESP_LOGE(_tag, "failed to create data lock");
        return;
    }
    /* 绑定 APP_CPU (core 1): worker 会发 HTTPS (GLM 配额直连
       open.bigmodel.cn), 而 core 0 的中断槽被 ir_bridge 的 RMT 占满
       (见 AGENT_HANDOFF 2026-09-23 记录), 任何 core-0 TLS 的 RSA
       硬件加速初始化都会 abort - 2026-10-14 屏保数据源增多后
       随机重启变须繁, 按同一修复模式绑核 */
    TaskHandle_t worker = xTaskCreateStaticPinnedToCore(
        _data_worker_task, "data_worker", DATA_WORKER_STACK_BYTES,
        this, 5, s_data_worker_stack, &s_data_worker_tcb, APP_CPU_NUM);
    if (worker == nullptr)
    {
        ESP_LOGE(_tag, "failed to create data worker");
    }
    else
    {
        ESP_LOGI(_tag, "data_worker started (free=%u largest=%u)",
                 static_cast<unsigned>(esp_get_free_heap_size()),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
}

void Launcher::_data_worker_task(void* arg)
{
    auto* self = (Launcher*)arg;
    auto& data = self->_data;

    while (true)
    {
        /* 分片睡眠: 平时仍是 1s 节拍, 但时钟页旋钮调音量 (fetch/push
           信箱) 时提前唤醒, 推送延迟从 ~1s 降到 ~50ms. volatile 标志
           单字读, 免锁窥视即可. */
        for (int i = 0; i < 20; i++)
        {
            if (data.volume_fetch_pending || data.volume_push_pending)
                break;
            vTaskDelay(pdMS_TO_TICKS(50));
        }

        /* 屏保时钟页旋钮的音量信箱: 取值 (HA get_state) / 推送
           (volume_set; 静音时上旋先解除 - 语义与 AppSonos::_push_volume
           相同, 静音扬声器会吞掉 volume_set). 放在循环最顶部, 不受下方
           各轮询的锁失败 continue 影响. 两次 HA 调用之间最小间隔 400ms
           已由 tick 侧防抖保证. 失败不自动重试: 下一次旋钮步进会重新
           置位, 本地值保留让 HUD 不回跳. */
        if (data.volume_fetch_pending)
        {
            auto st = HA_CLIENT::get_state(SONOS_HA_BASE_URL, SONOS_HA_TOKEN,
                                           SONOS_POD_ENTITY_ID);
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
            {
                if (st.ok)
                {
                    data.ha_volume = st.volume;
                    data.ha_muted = st.muted;
                    data.volume_last_ha_ms = millis();
                }
                /* 失败: ha_volume 保持 -1 (HUD 显示 VOL --), tick 侧
                   冷却后重试 */
                data.volume_fetch_pending = false;
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
            if (!st.ok)
                ESP_LOGW("Launcher", "volume fetch failed (http %d)", st.http_status);
        }

        if (data.volume_push_pending)
        {
            float volume = 0.0f;
            bool muted = false, up_intent = false;
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
            {
                volume = data.volume_push_value;
                muted = data.ha_muted;
                up_intent = data.volume_up_intent;
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }

            bool ok = true;
            if (muted && up_intent)
            {
                /* 静音 + 上旋: 先解除静音, 否则 volume_set 被吞 (AppSonos
                   同款行为); 下旋保留静音, 刻意静音的音箱不应突然出声 */
                ok = HA_CLIENT::set_mute(SONOS_HA_BASE_URL, SONOS_HA_TOKEN,
                                         SONOS_POD_ENTITY_ID, false);
                if (ok)
                {
                    if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
                    {
                        data.ha_muted = false;
                        xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
                    }
                }
            }
            if (ok)
                ok = HA_CLIENT::set_volume(SONOS_HA_BASE_URL, SONOS_HA_TOKEN,
                                           SONOS_POD_ENTITY_ID, volume);

            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
            {
                data.volume_push_pending = false;
                data.volume_up_intent = false;
                if (ok)
                    data.volume_last_ha_ms = millis();
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
            if (!ok)
                ESP_LOGW("Launcher", "volume push failed (vol %.0f%%)", volume * 100.0f);
        }

        /* Weather: 10 minutes when healthy, 30s retry while failing.
           Agenda: 5 minutes. force_poll pulls all of
           them immediately (screensaver entry). */
        bool force;
        {
            /* Also take the lock for the flag clear - tiny window but
               keep it clean vs the launcher setting it meanwhile. */
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) != pdTRUE)
                continue;
            force = data.force_poll;
            data.force_poll = false;
            xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
        }

        uint32_t now = millis();
        static bool s_weather_last_ok = false;
        const uint32_t weather_period = s_weather_last_ok ? 600000U : 30000U;

        if (force || data.weather_last_poll_ms == 0 || now - data.weather_last_poll_ms > weather_period)
        {
            auto w = WEATHER_CLIENT::get_weather();
            s_weather_last_ok = w.ok;
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
            {
                if (w.ok)
                    data.weather = w;
                data.weather_last_poll_ms = millis();
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
        }

        /* 行程/提醒 (Apple 日历+提醒, hermes /agenda): 5min 节奏.
           失败保旧值 - CalDAV 慢或不通时不让屏保行闪烁消失. */
        if (force || now - data.agenda_last_poll_ms > 300000)
        {
            auto a = AGENDA_CLIENT::get_agenda(WEATHER_SERVER_URL);
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
            {
                if (a.ok)
                    data.agenda = a;
                data.agenda_last_poll_ms = millis();
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
        }

        /* 国内股指 (屏保第二页, 腾讯行情经 hermes 转发): 2min 节奏,
           失败保旧值 (服务端也有 60s 缓存, 请求即时返回) */
        if (force || now - data.indices_last_poll_ms > 120000)
        {
            auto idx = INDICES_CLIENT::get_indices(WEATHER_SERVER_URL);
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
            {
                if (idx.ok)
                    data.indices = std::move(idx);
                data.indices_last_poll_ms = millis();
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
        }

        /* 自选股 (屏保第三页, hermes /api/stocks/portfolio): 2min 节奏
           (服务端 30s 缓存), 失败保旧值; 进入自选股页时立即拉一次
           (watchlist_refresh_now, 非交易时段就靠这一次保持新鲜) */
        {
            bool refresh_now = false;
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
            {
                refresh_now = data.watchlist_refresh_now;
                data.watchlist_refresh_now = false;
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
            if (force || refresh_now || now - data.watchlist_last_poll_ms > 120000)
            {
                auto wl = STOCK_CLIENT::get_portfolio(WEATHER_SERVER_URL);
                if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
                {
                    if (!wl.empty())
                    {
                        data.watchlist = std::move(wl);
                        data.watchlist_ok = true;
                    }
                    data.watchlist_last_poll_ms = millis();
                    xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
                }
            }
        }

        /* 交易时段 + 屏保停留在自选股页: 每 2s 只刷价格 (轻量
           /api/stocks/quotes, 不重拉列表/分析). want_fast_quotes 由
           tick 按页码和交易时段维护; 失败保旧值. */
        {
            static uint32_t s_last_quote_ms = 0;
            if (data.want_fast_quotes && millis() - s_last_quote_ms >= 2000)
            {
                s_last_quote_ms = millis();
                char codes[192] = { 0 };
                if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(50)) == pdTRUE)
                {
                    size_t off = 0;
                    for (const auto& s : data.watchlist)
                    {
                        if (off + s.code.size() + 1 >= sizeof(codes))
                            break;
                        off += (size_t)snprintf(codes + off, sizeof(codes) - off, "%s%s",
                                                off > 0 ? "," : "", s.code.c_str());
                    }
                    xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
                }
                if (codes[0] != '\0')
                {
                    auto quotes = STOCK_CLIENT::get_quotes(WEATHER_SERVER_URL, codes);
                    if (!quotes.empty() &&
                        xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, pdMS_TO_TICKS(100)) == pdTRUE)
                    {
                        for (const auto& q : quotes)
                            for (auto& s : data.watchlist)
                                if (s.code == q.code)
                                {
                                    s.price = q.price;
                                    s.chg = q.chg;
                                    s.abs_chg = q.abs_chg;
                                }
                        xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
                    }
                }
            }
        }

        /* 市场概览 (屏保第四页: 比特币/黄金/汇率/布油): 2min 节奏
           (服务端 60s 缓存), 失败保旧值 */
        if (force || now - data.market_last_poll_ms > 120000)
        {
            auto mk = MARKET_CLIENT::get_market(WEATHER_SERVER_URL);
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
            {
                if (mk.ok)
                    data.market = std::move(mk);
                data.market_last_poll_ms = millis();
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
        }

        /* GLM 5h 用量: 5min 节奏 (百分比变化慢; REST 倒计时由重置时刻
           在 LED 侧本地实时推算, 不依赖轮询密度). 失败保持旧数据. */
        if (force || now - data.glm_last_poll_ms > 300000)
        {
            /* LAN cache first (milliseconds), direct bigmodel as fallback - 
               same data source as the WiFi_Scan quota page. */
            auto q = GLM_CLIENT::get_quota(QUOTA_API_BASE_URL, GLM_API_KEY);
            if (q.ok && (q.win5h.present || q.weekly.present))
            {
                const auto& w = q.win5h.present ? q.win5h : q.weekly;
                LED_MATRIX::set_glm(true, w.remaining_pct, w.reset_epoch_ms);
            }
            if (xSemaphoreTake((SemaphoreHandle_t)self->_data_lock, portMAX_DELAY) == pdTRUE)
            {
                data.glm_last_poll_ms = millis();
                /* 屏保边缘用量环只认真正的 5h 窗口 (weekly 兜底会让
                   百分比失真); 失败时保留旧值不回退到 -1. */
                if (q.ok && q.win5h.present)
                    data.glm_5h_remaining_pct = q.win5h.remaining_pct;
                xSemaphoreGive((SemaphoreHandle_t)self->_data_lock);
            }
        }
    }
}


void Launcher::onRunning()
{
    /* Retry NTP if RTC holds garbage (e.g. after flash with dead battery) */
    static uint32_t ntp_retry_ms = 0;
    if (millis() - ntp_retry_ms > 30000)
    {
        struct tm now;
        _data.hal->rtc.getTime(now);
        if (now.tm_hour > 23 || now.tm_min > 59 || now.tm_mday > 31 || now.tm_mon > 11)
        {
            ESP_LOGW("Launcher", "RTC garbage detected, retrying NTP...");
            NTP_SYNC::sync_rtc_time(_data.hal, 15000);
        }
        ntp_retry_ms = millis();
    }

    /* Weather is slow-changing: refresh every 10 minutes - but on
       failure retry in 30s so a flaky WiFi link self-heals quickly
       instead of blanking the screensaver for a full cycle. All polls
       run on _data_worker_task - nothing network touches this task. */

    _screensaver_tick();
    if (!_data.screensaver_on)
    {
        _launcher_loop();
    }
}
