/**
 * @file ir_service.cpp
 */
#include "ir_service.h"

#include <cstring>

#include "driver/gpio.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_tx.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

namespace IR_SERVICE
{
    namespace
    {
        constexpr const char* TAG = "ir_service";
        constexpr int IR_TX_GPIO = 2;
        constexpr int IR_RX_GPIO = 1;
        constexpr uint32_t RMT_RESOLUTION_HZ = 1000000;
        constexpr size_t MAX_SYMBOLS = 256;
        constexpr uint32_t LEARN_TIMEOUT_MS = 15000;
        constexpr uint32_t FRAME_MAGIC = 0x49524631;  // "IRF1"
        constexpr uint16_t FRAME_VERSION = 1;

        struct StoredFrame
        {
            uint32_t magic = FRAME_MAGIC;
            uint16_t version = FRAME_VERSION;
            uint16_t symbol_count = 0;
            rmt_symbol_word_t symbols[MAX_SYMBOLS] = {};
        };

        rmt_channel_handle_t s_tx_channel = nullptr;
        rmt_channel_handle_t s_rx_channel = nullptr;
        rmt_encoder_handle_t s_copy_encoder = nullptr;
        QueueHandle_t s_receive_queue = nullptr;
        SemaphoreHandle_t s_mutex = nullptr;
        rmt_symbol_word_t s_receive_symbols[MAX_SYMBOLS] = {};
        Slot s_learning_slot = Slot::TvPower;
        LearnCallback s_learn_callback = nullptr;
        bool s_initialized = false;
        bool s_learning = false;

        constexpr const char* SLOT_NAMES[] = {
            "tv_power",
            "tv_volume_up",
            "tv_volume_down",
            "ac_power",
            "ac_cool_24",
            "ac_cool_26",
            "ac_off",
        };

        constexpr const char* NVS_KEYS[] = {
            "tv_pwr",
            "tv_vup",
            "tv_vdn",
            "ac_pwr",
            "ac_c24",
            "ac_c26",
            "ac_off",
        };

        constexpr size_t SLOT_COUNT = sizeof(SLOT_NAMES) / sizeof(SLOT_NAMES[0]);

        size_t _slot_index(Slot slot)
        {
            const size_t index = static_cast<size_t>(slot);
            return index < SLOT_COUNT ? index : 0;
        }

        bool _load_frame(Slot slot, StoredFrame& frame)
        {
            nvs_handle_t handle;
            esp_err_t err = nvs_open("ir_codes", NVS_READONLY, &handle);
            if (err != ESP_OK)
            {
                return false;
            }

            size_t size = sizeof(frame);
            err = nvs_get_blob(handle, NVS_KEYS[_slot_index(slot)], &frame, &size);
            nvs_close(handle);
            if (err != ESP_OK || size != sizeof(frame) || frame.magic != FRAME_MAGIC ||
                frame.version != FRAME_VERSION || frame.symbol_count == 0 ||
                frame.symbol_count > MAX_SYMBOLS)
            {
                return false;
            }
            return true;
        }

        bool _save_frame(Slot slot, const StoredFrame& frame)
        {
            nvs_handle_t handle = 0;
            esp_err_t err = nvs_open("ir_codes", NVS_READWRITE, &handle);
            if (err == ESP_OK)
            {
                err = nvs_set_blob(handle, NVS_KEYS[_slot_index(slot)], &frame, sizeof(frame));
            }
            if (err == ESP_OK)
            {
                err = nvs_commit(handle);
            }
            if (handle != 0)
            {
                nvs_close(handle);
            }
            if (err != ESP_OK)
            {
                ESP_LOGE(TAG, "save %s failed: %s", slot_name(slot), esp_err_to_name(err));
                return false;
            }
            return true;
        }

        bool IRAM_ATTR _receive_done_callback(rmt_channel_handle_t,
                                              const rmt_rx_done_event_data_t* data,
                                              void*)
        {
            BaseType_t higher_priority_task_woken = pdFALSE;
            xQueueSendFromISR(s_receive_queue, data, &higher_priority_task_woken);
            return higher_priority_task_woken == pdTRUE;
        }

        void _finish_learning(const LearnResult& result)
        {
            LearnCallback callback = s_learn_callback;
            if (callback != nullptr)
            {
                callback(result);
            }
        }

        void _learn_task(void*)
        {
            rmt_rx_done_event_data_t received = {};
            LearnResult result = {};

            xSemaphoreTake(s_mutex, portMAX_DELAY);
            result.slot = s_learning_slot;
            xSemaphoreGive(s_mutex);

            if (xQueueReceive(s_receive_queue, &received, pdMS_TO_TICKS(LEARN_TIMEOUT_MS)) == pdPASS &&
                received.received_symbols != nullptr && received.num_symbols > 0 &&
                received.num_symbols <= MAX_SYMBOLS)
            {
                StoredFrame frame;
                frame.symbol_count = static_cast<uint16_t>(received.num_symbols);
                memcpy(frame.symbols, received.received_symbols,
                       received.num_symbols * sizeof(rmt_symbol_word_t));
                result.symbol_count = frame.symbol_count;
                result.ok = _save_frame(result.slot, frame);
                ESP_LOGI(TAG, "learn %s captured %u symbols", slot_name(result.slot),
                         result.symbol_count);
            }
            else
            {
                ESP_LOGW(TAG, "learn %s timed out or produced an invalid frame",
                         slot_name(result.slot));
                // A timeout leaves an RMT RX transaction active. Reset only the
                // receiver, preserving the configured carrier TX channel.
                rmt_disable(s_rx_channel);
                rmt_enable(s_rx_channel);
            }

            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_learning = false;
            xSemaphoreGive(s_mutex);
            _finish_learning(result);
            vTaskDelete(nullptr);
        }
    }

    const char* slot_name(Slot slot)
    {
        return SLOT_NAMES[_slot_index(slot)];
    }

    void set_learn_callback(LearnCallback callback)
    {
        s_learn_callback = callback;
    }

    void init()
    {
        if (s_initialized)
        {
            return;
        }

        s_mutex = xSemaphoreCreateMutex();
        s_receive_queue = xQueueCreate(1, sizeof(rmt_rx_done_event_data_t));
        if (s_mutex == nullptr || s_receive_queue == nullptr)
        {
            ESP_LOGE(TAG, "unable to allocate synchronization objects");
            return;
        }

        rmt_tx_channel_config_t tx_config = {};
        tx_config.clk_src = RMT_CLK_SRC_DEFAULT;
        tx_config.resolution_hz = RMT_RESOLUTION_HZ;
        tx_config.mem_block_symbols = 256;
        tx_config.trans_queue_depth = 1;
        tx_config.gpio_num = static_cast<gpio_num_t>(IR_TX_GPIO);
        // ESP32-S3 supports RMT DMA. Without it, a 256-symbol TX allocation
        // consumes all four 64-symbol memory blocks and leaves no RX channel.
        tx_config.flags.with_dma = 1;
        if (rmt_new_tx_channel(&tx_config, &s_tx_channel) != ESP_OK)
        {
            ESP_LOGE(TAG, "rmt_new_tx_channel failed");
            return;
        }

        rmt_carrier_config_t carrier_config = {};
        carrier_config.frequency_hz = 38000;
        carrier_config.duty_cycle = 0.33f;
        if (rmt_apply_carrier(s_tx_channel, &carrier_config) != ESP_OK)
        {
            ESP_LOGE(TAG, "rmt_apply_carrier failed");
            return;
        }

        rmt_rx_channel_config_t rx_config = {};
        rx_config.clk_src = RMT_CLK_SRC_DEFAULT;
        rx_config.resolution_hz = RMT_RESOLUTION_HZ;
        rx_config.mem_block_symbols = MAX_SYMBOLS;
        rx_config.gpio_num = static_cast<gpio_num_t>(IR_RX_GPIO);
        rx_config.flags.with_dma = 1;
        // The 38 kHz receiver is active-low; inversion maps an incoming
        // carrier mark to RMT high, which is what TX carrier modulation uses.
        rx_config.flags.invert_in = 1;
        if (rmt_new_rx_channel(&rx_config, &s_rx_channel) != ESP_OK)
        {
            ESP_LOGE(TAG, "rmt_new_rx_channel failed");
            return;
        }

        rmt_rx_event_callbacks_t callbacks = {};
        callbacks.on_recv_done = _receive_done_callback;
        if (rmt_rx_register_event_callbacks(s_rx_channel, &callbacks, nullptr) != ESP_OK)
        {
            ESP_LOGE(TAG, "rmt_rx_register_event_callbacks failed");
            return;
        }

        rmt_copy_encoder_config_t encoder_config = {};
        if (rmt_new_copy_encoder(&encoder_config, &s_copy_encoder) != ESP_OK)
        {
            ESP_LOGE(TAG, "rmt_new_copy_encoder failed");
            return;
        }

        if (rmt_enable(s_tx_channel) != ESP_OK || rmt_enable(s_rx_channel) != ESP_OK)
        {
            ESP_LOGE(TAG, "unable to enable RMT channels");
            return;
        }

        s_initialized = true;
        ESP_LOGI(TAG, "ready: PORT.B TX=G%d RX=G%d", IR_TX_GPIO, IR_RX_GPIO);
    }

    bool learn(Slot slot)
    {
        if (!s_initialized)
        {
            return false;
        }

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_learning)
        {
            xSemaphoreGive(s_mutex);
            return false;
        }
        s_learning = true;
        s_learning_slot = slot;
        xQueueReset(s_receive_queue);
        xSemaphoreGive(s_mutex);

        rmt_receive_config_t receive_config = {};
        // ESP-IDF RMT hardware accepts only a small glitch threshold here;
        // 1 us still filters line noise while preserving standard IR marks.
        receive_config.signal_range_min_ns = 1000;
        receive_config.signal_range_max_ns = 30000000;
        esp_err_t err = rmt_receive(s_rx_channel, s_receive_symbols, sizeof(s_receive_symbols),
                                    &receive_config);
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "learn %s cannot start: %s", slot_name(slot), esp_err_to_name(err));
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_learning = false;
            xSemaphoreGive(s_mutex);
            return false;
        }

        if (xTaskCreate(_learn_task, "ir_learn", 4096, nullptr, 5, nullptr) != pdPASS)
        {
            rmt_disable(s_rx_channel);
            rmt_enable(s_rx_channel);
            xSemaphoreTake(s_mutex, portMAX_DELAY);
            s_learning = false;
            xSemaphoreGive(s_mutex);
            return false;
        }

        ESP_LOGI(TAG, "learning %s for %lu ms", slot_name(slot),
                 static_cast<unsigned long>(LEARN_TIMEOUT_MS));
        return true;
    }

    bool send(Slot slot)
    {
        if (!s_initialized)
        {
            return false;
        }

        StoredFrame frame;
        if (!_load_frame(slot, frame))
        {
            ESP_LOGW(TAG, "no learned frame for %s", slot_name(slot));
            return false;
        }

        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (s_learning)
        {
            xSemaphoreGive(s_mutex);
            ESP_LOGW(TAG, "send %s rejected while learning", slot_name(slot));
            return false;
        }

        rmt_transmit_config_t transmit_config = {};
        esp_err_t err = rmt_transmit(s_tx_channel, s_copy_encoder, frame.symbols,
                                     frame.symbol_count * sizeof(rmt_symbol_word_t),
                                     &transmit_config);
        if (err == ESP_OK)
        {
            err = rmt_tx_wait_all_done(s_tx_channel, 1000);
        }
        xSemaphoreGive(s_mutex);

        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "send %s failed: %s", slot_name(slot), esp_err_to_name(err));
            return false;
        }
        ESP_LOGI(TAG, "sent %s (%u symbols)", slot_name(slot), frame.symbol_count);
        return true;
    }

    bool has_code(Slot slot)
    {
        StoredFrame frame;
        return _load_frame(slot, frame);
    }
}
