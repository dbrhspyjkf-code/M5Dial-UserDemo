/**
 * @file gui_wifi_scan.h
 * @brief Renderer for the GLM quota + DeepSeek balance dual viewer.
 * Pure display — takes the client structs, draws them. No state or
 * network calls here.
 */
#pragma once
#include "../../utilities/gui_base/gui_base.h"
#include "../../utilities/glm_client/glm_client.h"
#include "../../utilities/deepseek_client/deepseek_client.h"
#include <string>


class GUI_WiFi_Scan : public GUI_Base
{
    private:
        void _draw_page_dots(int active_index, int total);
        void _draw_bar(int x, int y, int w, int h, int remaining_pct);
        std::string _fmt_in(long long reset_epoch_ms);

    public:
        void init() override;

        /**
         * @brief Render the loading/error screen
         */
        void renderStatus(const std::string& line1, const std::string& line2);

        /**
         * @brief Render the GLM Coding Plan quota page: 5h window
         * percent + progress bar + reset countdown, plus the credits and
         * weekly summary whenever the data source provides them (the LAN
         * cache only carries the 5h percentage, the direct vendor call
         * carries everything).
         */
        void renderGlmPage(const GLM_CLIENT::QuotaInfo& quota);

        /**
         * @brief Render the DeepSeek balance page
         */
        void renderDeepSeekPage(const DEEPSEEK_CLIENT::BalanceInfo& balance);
};
