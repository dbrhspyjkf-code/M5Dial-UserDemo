/**
 * @file gui_wifi_scan.cpp
 */
#include "gui_wifi_scan.h"
#include <cstdio>
#include <ctime>


/* Round 240x240 screen: keep everything inside the y42..y214 band
   (icon sits above, quit arrow below) like the previous layout. */
namespace
{
    constexpr int TITLE_Y = 52;
    constexpr int DOTS_Y = 72;

    constexpr int BAR_X = 42;
    constexpr int BAR_Y = 138;
    constexpr int BAR_W = 156;
    constexpr int BAR_H = 10;

    constexpr long long EPOCH_2020_MS = 1577836800000LL; /* clock-unsynced guard */
}


void GUI_WiFi_Scan::init()
{
}


void GUI_WiFi_Scan::_draw_page_dots(int active_index, int total)
{
    const int spacing = 18;
    const int start_x = _canvas_half_width - (total - 1) * spacing / 2;
    for (int i = 0; i < total; i++)
    {
        const bool active = (i == active_index);
        _canvas->fillCircle(start_x + i * spacing, DOTS_Y, active ? 4 : 2,
                            active ? TFT_WHITE : TFT_DARKGRAY);
    }
}


void GUI_WiFi_Scan::_draw_bar(int x, int y, int w, int h, int remaining_pct)
{
    if (remaining_pct < 0) remaining_pct = 0;
    if (remaining_pct > 100) remaining_pct = 100;

    uint32_t color = TFT_GREEN;
    if (remaining_pct <= 15) color = TFT_RED;
    else if (remaining_pct <= 35) color = TFT_ORANGE;

    _canvas->fillRoundRect(x, y, w, h, h / 2, TFT_DARKGRAY);
    const int fill_w = (w - 4) * remaining_pct / 100;
    if (fill_w > 0)
        _canvas->fillRoundRect(x + 2, y + 2, fill_w, h - 4, (h - 4) / 2, color);
}


std::string GUI_WiFi_Scan::_fmt_in(long long reset_epoch_ms)
{
    if (reset_epoch_ms <= 0)
        return "";

    const long long now_ms = (long long)time(nullptr) * 1000;
    if (now_ms < EPOCH_2020_MS)
        return ""; /* NTP not synced yet - relative time would be garbage */

    const long long mins = (reset_epoch_ms - now_ms) / 60000;
    if (mins <= 0)
        return "";

    char buf[32];
    if (mins < 60)
        snprintf(buf, sizeof(buf), "%d分钟后", (int)mins);
    else if (mins < 1440)
        snprintf(buf, sizeof(buf), "%d小时%02d分后", (int)(mins / 60), (int)(mins % 60));
    else
        snprintf(buf, sizeof(buf), "%d天后", (int)(mins / 1440));
    return std::string(buf);
}


void GUI_WiFi_Scan::renderStatus(const std::string& line1, const std::string& line2)
{
    _canvas->fillScreen(_theme_color);
    _draw_top_icon();

    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(line1.c_str(), _canvas_half_width, 112);

    _canvas->setFont(&fonts::Font0);
    _canvas->setTextSize(1);
    _canvas->drawCenterString(line2.c_str(), _canvas_half_width, 150);

    _draw_quit_button();
    _canvas->pushSprite(0, 0);
}


void GUI_WiFi_Scan::renderGlmPage(const GLM_CLIENT::QuotaInfo& quota)
{
    _canvas->fillScreen(_theme_color);
    _draw_top_icon();

    /* Title: "GLM PRO" / "GLM" */
    char title[24];
    if (!quota.level.empty())
    {
        char level[12];
        snprintf(level, sizeof(level), "%s", quota.level.c_str());
        for (char* p = level; *p; ++p)
            if (*p >= 'a' && *p <= 'z') *p -= 'a' - 'A';
        snprintf(title, sizeof(title), "GLM %s", level);
    }
    else
    {
        snprintf(title, sizeof(title), "GLM");
    }

    _canvas->setFont(&fonts::Font0);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->setTextSize(2);
    _canvas->drawCenterString(title, _canvas_half_width, TITLE_Y);

    _draw_page_dots(0, 2);

    /* The 5h window is the primary block; fall back to weekly-only if
       the API returned a single window. */
    const GLM_CLIENT::WindowInfo* primary =
        quota.win5h.present ? &quota.win5h :
        (quota.weekly.present ? &quota.weekly : nullptr);
    const GLM_CLIENT::WindowInfo* secondary =
        (quota.win5h.present && quota.weekly.present) ? &quota.weekly : nullptr;

    if (primary == nullptr)
    {
        _canvas->setFont(GUI_FONT_CN_SMALL);
        _canvas->drawCenterString("用量数据缺失", _canvas_half_width, 120);
        _draw_quit_button();
        _canvas->pushSprite(0, 0);
        return;
    }

    /* Big remaining percent */
    char pct_buf[8];
    snprintf(pct_buf, sizeof(pct_buf), "%d%%", primary->remaining_pct);
    _canvas->setFont(&fonts::Font0);
    _canvas->setTextSize(3);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->drawCenterString(pct_buf, _canvas_half_width, 104);

    _draw_bar(BAR_X, BAR_Y, BAR_W, BAR_H, primary->remaining_pct);

    /* Credits remaining / total. The LAN cache carries only the 5h
       percentage, so when the total is unknown skip the line instead of
       printing a misleading "0 / 0". */
    if (primary->total > 0)
    {
        char credits_buf[24];
        snprintf(credits_buf, sizeof(credits_buf), "%d / %d",
                 primary->remaining, primary->total);
        _canvas->setTextSize(2);
        _canvas->drawCenterString(credits_buf, _canvas_half_width, 156);
    }

    /* 5h reset countdown */
    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);
    _canvas->setTextColor(TFT_SILVER);
    const std::string reset_rel = _fmt_in(primary->reset_epoch_ms);
    if (!reset_rel.empty())
    {
        char reset_buf[48];
        snprintf(reset_buf, sizeof(reset_buf), "重置 %s", reset_rel.c_str());
        _canvas->drawCenterString(reset_buf, _canvas_half_width, 178);
    }

    /* Weekly summary. When the week is the bucket that ran out, the 5h
       block above can still read 100% (the bucket is simply untouched),
       so spell the state out instead of printing "周剩余 0%". */
    if (secondary != nullptr)
    {
        const std::string week_rel = _fmt_in(secondary->reset_epoch_ms);
        char week_buf[56];
        if (secondary->remaining_pct <= 0)
        {
            if (week_rel.empty())
                snprintf(week_buf, sizeof(week_buf), "周额度已用完");
            else
                snprintf(week_buf, sizeof(week_buf), "周额度已用完 %s",
                         week_rel.c_str());
            _canvas->setTextColor(TFT_RED);
        }
        else if (week_rel.empty())
        {
            snprintf(week_buf, sizeof(week_buf), "周剩余 %d%%",
                     secondary->remaining_pct);
        }
        else
        {
            snprintf(week_buf, sizeof(week_buf), "周剩余 %d%% %s",
                     secondary->remaining_pct, week_rel.c_str());
        }
        _canvas->drawCenterString(week_buf, _canvas_half_width, 196);
    }

    _draw_quit_button();
    _canvas->pushSprite(0, 0);
}


void GUI_WiFi_Scan::renderDeepSeekPage(const DEEPSEEK_CLIENT::BalanceInfo& balance)
{
    _canvas->fillScreen(_theme_color);
    _draw_top_icon();

    _canvas->setFont(&fonts::Font0);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->setTextSize(2);
    _canvas->drawCenterString("DEEPSEEK", _canvas_half_width, TITLE_Y);

    _draw_page_dots(1, 2);

    /* Big total balance */
    char total_buf[32];
    snprintf(total_buf, sizeof(total_buf), "%s %s",
             balance.total_balance.c_str(), balance.currency.c_str());
    _canvas->setTextSize(3);
    _canvas->drawCenterString(total_buf, _canvas_half_width, 100);

    /* Granted / topped-up breakdown */
    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextSize(1);
    _canvas->setTextColor(TFT_SILVER);

    char topup_buf[40];
    snprintf(topup_buf, sizeof(topup_buf), "充值 %s", balance.topped_up_balance.c_str());
    _canvas->drawCenterString(topup_buf, _canvas_half_width, 148);

    char free_buf[40];
    snprintf(free_buf, sizeof(free_buf), "赠送 %s", balance.granted_balance.c_str());
    _canvas->drawCenterString(free_buf, _canvas_half_width, 170);

    if (!balance.is_available)
    {
        _canvas->setTextColor(TFT_RED);
        _canvas->drawCenterString("账户不可用", _canvas_half_width, 192);
    }

    _draw_quit_button();
    _canvas->pushSprite(0, 0);
}
