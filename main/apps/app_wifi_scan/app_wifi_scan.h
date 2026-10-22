/**
 * @file app_wifi_scan.h
 * @brief Read-only dual viewer for the GLM Coding Plan quota and the
 * DeepSeek API balance, each fetched once per app open. Both read the
 * LAN cache on the orangepi box (deepseek_config.h: QUOTA_API_BASE_URL);
 * GLM falls back to a direct bigmodel call when the cache is empty. No
 * writes to any server - this app is display-only. Turn the dial or
 * swipe left/right to flip between the GLM and DeepSeek pages; the
 * encoder button quits, same convention as every other app.
 */
#pragma once
#include "../app.h"
#include "../../hal/hal.h"
#include "gui/gui_wifi_scan.h"
#include "deepseek_config.h"
#include "../utilities/deepseek_client/deepseek_client.h"
#include "../utilities/glm_client/glm_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"


namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace WIFI_SCAN
        {
            enum class State { PENDING, OK, FAILED };
            enum class Page { GLM = 0, DEEPSEEK = 1 };
            enum class FetchWhat { BOTH, GLM, DS };

            struct Data_t
            {
                HAL::HAL* hal = nullptr;

                Page page = Page::GLM;

                State glm_state = State::PENDING;
                State ds_state = State::PENDING;

                GLM_CLIENT::QuotaInfo glm;
                DEEPSEEK_CLIENT::BalanceInfo balance;
            };
        }

        class WiFi_Scan : public APP_BASE
        {
            private:
                const char* _tag = "deepseek";

                void _handle_touch();
                void _handle_encoder();
                void _render();
                void _fetch_glm();
                void _fetch_deepseek();
                static void _fetch_task(void* arg);
                void _run_fetches(WIFI_SCAN::FetchWhat what);
                void _refetch_current_page();

            public:
                WIFI_SCAN::Data_t _data;
                GUI_WiFi_Scan _gui;

                GUI_Base* getGui() override { return &_gui; }

                void onSetup();
                void onCreate();
                void onRunning();
                void onDestroy();
        };
    }

    namespace USER_APP
    {
        namespace WIFI_SCAN
        {
            /* Pinned-fetch job shared with the core-1 helper task */
            struct FetchJob
            {
                WiFi_Scan* app;
                FetchWhat what;
                SemaphoreHandle_t done;
            };
        }
    }
}
