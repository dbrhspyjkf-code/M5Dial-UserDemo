/**
 * @file main.cpp
 * @author Forairaaaaa
 * @brief
 * @version 0.1
 * @date 2023-07-07
 *
 * @copyright Copyright (c) 2023
 *
 */
#include "hal/hal.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "apps/app.h"
#include "apps/launcher/launcher.h"
#include "apps/app_factory_test/app_factory_test.h"
#include "apps/utilities/wifi_connect_wrap/wifi_connect_wrap.h"
#include "apps/utilities/ha_client/ha_client.h"
#include "apps/utilities/ir_bridge/ir_bridge.h"
#include "apps/utilities/rfid_service/rfid_service.h"
#include "apps/utilities/rfid_service/rfid_service_config.h"
#include "apps/utilities/idle_screen/idle_screen.h"
#include "apps/utilities/ntp_sync/ntp_sync.h"
#include "apps/utilities/led_matrix/led_matrix.h"
#include "apps/utilities/album_art_stream/album_art_stream.h"
#include "esp_system.h"

#define delay(ms) vTaskDelay(pdMS_TO_TICKS(ms))

/* Boot self-report: how did the PREVIOUS reset come in? ESP_RST_SW =
   a designed reboot path (TP heal ladder 终端重启 / 长按旋钮 3s);
   ESP_RST_PANIC = crash (需要抓串口回溯); brownout = 供电. */
static void _log_reset_reason(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    switch (r)
    {
        case ESP_RST_SW:      ESP_LOGW("main", "reset reason: SW restart (designed reboot path)"); break;
        case ESP_RST_PANIC:   ESP_LOGE("main", "reset reason: PANIC (crash - need serial backtrace)"); break;
        case ESP_RST_TASK_WDT: ESP_LOGE("main", "reset reason: task WDT"); break;
        case ESP_RST_INT_WDT: ESP_LOGE("main", "reset reason: interrupt WDT"); break;
        case ESP_RST_WDT:     ESP_LOGW("main", "reset reason: other WDT"); break;
        case ESP_RST_BROWNOUT: ESP_LOGE("main", "reset reason: BROWNOUT (power)"); break;
        case ESP_RST_POWERON: ESP_LOGI("main", "reset reason: power-on"); break;
        case ESP_RST_DEEPSLEEP: ESP_LOGI("main", "reset reason: deep-sleep wake"); break;
        case ESP_RST_SDIO:    ESP_LOGI("main", "reset reason: SDIO"); break;
        default:              ESP_LOGI("main", "reset reason: unknown (%d)", static_cast<int>(r)); break;
    }
}

extern "C" void app_main(void)
{
    _log_reset_reason();

    HAL::HAL hal;

    /* Hardware init */
    hal.init();

    /* Reserve the album-art HTTPS staging buffer here, while the heap is
       still contiguous: by the time a player polls for covers the largest
       free block is a few KB and the allocation always failed. */
    ESP_LOGI("main", "album-art staging buffer: %u B",
             static_cast<unsigned>(ALBUM_ART::reserve_staging()));
    ESP_LOGI("main", "queue-header buffer: %u B",
             static_cast<unsigned>(HA_CLIENT::reserve_queue_buffer()));
    // HAL::encoder_test(hal);
    // HAL::tp_test(hal);
    // HAL::rtc_test(hal);

    /* Persistent WiFi + always-on RFID service, so every HA app connects
       instantly and tapping the phone card works regardless of which
       app (if any) is open */
    WIFI_CONNECT::connect(RFID_WIFI_SSID, RFID_WIFI_PASSWORD, 8000);
    NTP_SYNC::sync_rtc_time(&hal, 30000);
    HA_CLIENT::init();
    IR_BRIDGE::init();
    RFID_SERVICE::init(&hal);

    /* PORT A 40x8 WS2812 灯阵通知器: STOCK ticker / 待机时钟.
       懒初始化, 不需要显示时完全不动 RMT; 见 led_matrix.h 头注释. */
    LED_MATRIX::init();

/* Check factory test mode */
#ifdef ENABLE_FACTORY_TEST
    bool factory_test_mode = false;

    if (!hal.encoder.btn.read())
    {
        uint16_t time_count = 0;
        while (!hal.encoder.btn.read())
        {
            delay(10);
            time_count++;
            if ((time_count * 10) > 1000)
            {
                factory_test_mode = true;
                break;
            }
        }
    }

    // factory_test_mode = true;
    if (factory_test_mode)
    {
        hal.buzz.tone(4000, 30);
        delay(50);
        hal.buzz.tone(4000, 30);

        MOONCAKE::USER_APP::FactoryTest factory_test;
        factory_test.setUserData((void*)&hal);
        factory_test.onSetup();
        factory_test.onCreate();
        while (1)
        {
            factory_test.onRunning();
        }
    }
#endif

    /* Start launcher */
    MOONCAKE::USER_APP::Launcher app_launcher;
    app_launcher.setUserData((void*)&hal);
    app_launcher.onSetup();
    app_launcher.onCreate();
    while (1)
    {
        if (!IDLE_SCREEN::tick(&hal))
        {
            app_launcher.onRunning();
        }
    }
}
