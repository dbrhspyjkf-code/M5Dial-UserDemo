/**
 * @file rfid_service.cpp
 */
#include "rfid_service.h"
#include "rfid_service_config.h"
#include "../ha_client/ha_client.h"
#include <rc522.h>
#include <cstdio>
#include <cstring>
#include <esp_log.h>


namespace RFID_SERVICE
{
    static const char* TAG = "rfid_service";

    static HAL::HAL* s_hal = nullptr;
    static rc522_handle_t s_rc522_handle;
    static uint64_t s_last_scanned_sn = 0;

    static void _turn_off_everything()
    {
        const struct { const char* domain; const char* entity; const char* name; } targets[] = {
            { "switch", RFID_SWITCH_1, "餐厅灯" },
            { "switch", RFID_SWITCH_2, "书台灯" },
            { "switch", RFID_SWITCH_3, "筒灯" },
            { "switch", RFID_SWITCH_4, "吸顶灯" },
            { "fan",    RFID_FAN_1,    "风扇" },
        };
        for (const auto& t : targets)
        {
            const bool ok = HA_CLIENT::call_service(RFID_HA_BASE_URL, RFID_HA_TOKEN, t.domain, "turn_off", t.entity);
            ESP_LOGI(TAG, "turn_off %s (%s): %s", t.name, t.entity, ok ? "ok" : "FAILED");
        }
    }

    static bool _is_phone_card(uint64_t sn)
    {
        if (sn == RFID_PHONE_CARD_SN)
            return true;
#if RFID_PHONE_CARD_SN_2 != 0
        if (sn == RFID_PHONE_CARD_SN_2)
            return true;
#endif
        return false;
    }

    static void _event_handler(void* arg, esp_event_base_t base, int32_t event_id, void* event_data)
    {
        if (event_id != RC522_EVENT_TAG_SCANNED)
            return;

        rc522_event_data_t* data = (rc522_event_data_t*)event_data;
        rc522_tag_t* tag = (rc522_tag_t*)data->ptr;

        s_last_scanned_sn = tag->serial_number;
        ESP_LOGI(TAG, "tag scanned: SN=%llu (expect %llu / %llu)",
                 (unsigned long long)s_last_scanned_sn,
                 (unsigned long long)RFID_PHONE_CARD_SN,
                 (unsigned long long)RFID_PHONE_CARD_SN_2);

        if (s_hal != nullptr)
        {
            s_hal->buzz.tone(4000, 100);
        }

        if (_is_phone_card(s_last_scanned_sn))
        {
            ESP_LOGI(TAG, "phone card matched -> turning off all");
            _turn_off_everything();
        }
        else
        {
            ESP_LOGI(TAG, "no match -> buzz only");
        }
    }

    void init(HAL::HAL* hal)
    {
        s_hal = hal;

        rc522_config_t config;
        memset(&config, 0, sizeof(rc522_config_t));
        config.transport = RC522_TRANSPORT_I2C;
        config.i2c.port = I2C_NUM_0;
        /* Default stack (4KB) overflows once the scan event handler makes
           blocking esp_http_client calls to Home Assistant - give it
           enough room for HTTP header/body allocations. */
        config.task_stack_size = 8192;

        rc522_create(&config, &s_rc522_handle);
        rc522_register_events(s_rc522_handle, RC522_EVENT_ANY, _event_handler, nullptr);
        rc522_start(s_rc522_handle);
    }

    uint64_t last_scanned_sn()
    {
        return s_last_scanned_sn;
    }

    rc522_handle_t reader()
    {
        return s_rc522_handle;
    }

    void pause_scan()
    {
        rc522_pause(s_rc522_handle);
        /* Let the scan task slide out of its current poll cycle - it
           only checks `scanning` between 125ms intervals, and a raw tag
           command racing a WUPA from the task scrambles the RC522's
           front-end state. */
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    void resume_scan()
    {
        rc522_start(s_rc522_handle);
    }
}
