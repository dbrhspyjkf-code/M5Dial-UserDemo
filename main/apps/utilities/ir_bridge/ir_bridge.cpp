/**
 * @file ir_bridge.cpp
 */
#include "ir_bridge.h"

#include <cstdio>
#include <cstring>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_log.h"
#include "mqtt_client.h"

#include "../ir_service/ir_service.h"
#include "ir_bridge_config.h"

namespace IR_BRIDGE
{
    namespace
    {
        constexpr const char* TAG = "ir_bridge";
        constexpr const char* COMMAND_TOPIC = "m5dial/ir/command";
        constexpr const char* STATUS_TOPIC = "m5dial/ir/status";
        constexpr const char* LEARNED_TOPIC = "m5dial/ir/learned";
        constexpr size_t MAX_COMMAND_BYTES = 192;

        struct SlotDescription
        {
            IR_SERVICE::Slot slot;
            const char* label;
        };

        constexpr SlotDescription SLOTS[] = {
            // Keep the `tv_power` slot identifier stable so the existing
            // learned NVS code remains available after this label correction.
            { IR_SERVICE::Slot::TvPower, "TV Box Power" },
            { IR_SERVICE::Slot::TvVolumeUp, "TV Volume Up" },
            { IR_SERVICE::Slot::TvVolumeDown, "TV Volume Down" },
            { IR_SERVICE::Slot::AcPower, "AC Power" },
            { IR_SERVICE::Slot::AcCool24, "AC Cool 24C" },
            { IR_SERVICE::Slot::AcCool26, "AC Cool 26C" },
            { IR_SERVICE::Slot::AcOff, "AC Off" },
        };

        esp_mqtt_client_handle_t s_client = nullptr;
        bool s_initialized = false;

        void _publish(const char* topic, const char* payload, int retain = 0)
        {
            if (s_client != nullptr)
            {
                esp_mqtt_client_publish(s_client, topic, payload, 0, 1, retain);
            }
        }

        void _publish_status(const char* status)
        {
            _publish(STATUS_TOPIC, status, 1);
        }

        bool _slot_from_name(const char* name, IR_SERVICE::Slot& slot)
        {
            if (name == nullptr)
            {
                return false;
            }
            for (const auto& description : SLOTS)
            {
                if (strcmp(name, IR_SERVICE::slot_name(description.slot)) == 0)
                {
                    slot = description.slot;
                    return true;
                }
            }
            return false;
        }

        void _publish_discovery_button(const SlotDescription& description, const char* action,
                                       const char* suffix, const char* title)
        {
            const char* slot = IR_SERVICE::slot_name(description.slot);
            char topic[192] = {};
            char payload[768] = {};
            snprintf(topic, sizeof(topic), "%s/button/m5dial_ir_%s_%s/config",
                     IR_MQTT_DISCOVERY_PREFIX, slot, suffix);
            snprintf(payload, sizeof(payload),
                     "{\"name\":\"%s %s\",\"unique_id\":\"m5dial_ir_%s_%s\","
                     "\"command_topic\":\"%s\","
                     "\"payload_press\":\"{\\\"action\\\":\\\"%s\\\",\\\"slot\\\":\\\"%s\\\"}\","
                     "\"availability_topic\":\"%s\",\"payload_available\":\"online\","
                     "\"payload_not_available\":\"offline\","
                     "\"device\":{\"identifiers\":[\"m5dial_ir_bridge\"],"
                     "\"name\":\"M5Dial IR Bridge\",\"manufacturer\":\"M5Stack\","
                     "\"model\":\"M5Dial\"}}",
                     title, description.label, slot, suffix, COMMAND_TOPIC, action, slot,
                     STATUS_TOPIC);
            _publish(topic, payload, 1);
        }

        void _publish_discovery()
        {
            for (const auto& description : SLOTS)
            {
                _publish_discovery_button(description, "send", "send", "Send");
                _publish_discovery_button(description, "learn", "learn", "Learn");
            }
        }

        void _learn_completed(const IR_SERVICE::LearnResult& result)
        {
            char payload[128] = {};
            snprintf(payload, sizeof(payload), "{\"slot\":\"%s\",\"ok\":%s,\"symbols\":%u}",
                     IR_SERVICE::slot_name(result.slot), result.ok ? "true" : "false",
                     result.symbol_count);
            _publish(LEARNED_TOPIC, payload, 0);
            ESP_LOGI(TAG, "learn %s: %s (%u symbols)", IR_SERVICE::slot_name(result.slot),
                     result.ok ? "saved" : "failed", result.symbol_count);
        }

        void _handle_command(const esp_mqtt_event_handle_t event)
        {
            if (event->current_data_offset != 0 || event->total_data_len != event->data_len ||
                event->data_len <= 0 || event->data_len >= static_cast<int>(MAX_COMMAND_BYTES) ||
                event->topic == nullptr || event->topic_len != static_cast<int>(strlen(COMMAND_TOPIC)) ||
                strncmp(event->topic, COMMAND_TOPIC, event->topic_len) != 0)
            {
                ESP_LOGW(TAG, "ignored fragmented, oversize, or unexpected MQTT command");
                return;
            }

            char command[MAX_COMMAND_BYTES] = {};
            memcpy(command, event->data, event->data_len);
            cJSON* root = cJSON_Parse(command);
            if (root == nullptr)
            {
                ESP_LOGW(TAG, "ignored malformed MQTT command");
                return;
            }

            const cJSON* action = cJSON_GetObjectItemCaseSensitive(root, "action");
            const cJSON* slot_value = cJSON_GetObjectItemCaseSensitive(root, "slot");
            IR_SERVICE::Slot slot;
            const bool valid = cJSON_IsString(action) && cJSON_IsString(slot_value) &&
                               _slot_from_name(slot_value->valuestring, slot);
            if (!valid)
            {
                ESP_LOGW(TAG, "ignored MQTT command with invalid action or slot");
                cJSON_Delete(root);
                return;
            }

            if (strcmp(action->valuestring, "learn") == 0)
            {
                if (!IR_SERVICE::learn(slot))
                {
                    _learn_completed({ slot, false, 0 });
                }
            }
            else if (strcmp(action->valuestring, "send") == 0)
            {
                if (!IR_SERVICE::send(slot))
                {
                    ESP_LOGW(TAG, "send command failed for %s", IR_SERVICE::slot_name(slot));
                }
            }
            else
            {
                ESP_LOGW(TAG, "ignored MQTT command with unsupported action");
            }
            cJSON_Delete(root);
        }

        void _mqtt_event_handler(void*, esp_event_base_t, int32_t event_id, void* event_data)
        {
            auto* event = static_cast<esp_mqtt_event_handle_t>(event_data);
            switch (static_cast<esp_mqtt_event_id_t>(event_id))
            {
                case MQTT_EVENT_CONNECTED:
                    ESP_LOGI(TAG, "connected to MQTT broker");
                    esp_mqtt_client_subscribe(event->client, COMMAND_TOPIC, 1);
                    _publish_status("online");
                    _publish_discovery();
                    break;
                case MQTT_EVENT_DISCONNECTED:
                    ESP_LOGW(TAG, "disconnected from MQTT broker");
                    break;
                case MQTT_EVENT_DATA:
                    _handle_command(event);
                    break;
                case MQTT_EVENT_ERROR:
                    ESP_LOGE(TAG, "MQTT connection error");
                    break;
                default:
                    break;
            }
        }
    }

    void init()
    {
        if (s_initialized)
        {
            return;
        }

        IR_SERVICE::init();
        IR_SERVICE::set_learn_callback(_learn_completed);

        esp_mqtt_client_config_t config = {};
        config.broker.address.uri = IR_MQTT_BROKER_URI;
        config.credentials.username = IR_MQTT_USERNAME;
        config.credentials.client_id = "m5dial-ir";
        config.credentials.authentication.password = IR_MQTT_PASSWORD;
        config.session.last_will.topic = STATUS_TOPIC;
        config.session.last_will.msg = "offline";
        config.session.last_will.qos = 1;
        config.session.last_will.retain = 1;
        config.session.keepalive = 30;

        s_client = esp_mqtt_client_init(&config);
        if (s_client == nullptr)
        {
            ESP_LOGE(TAG, "esp_mqtt_client_init failed");
            return;
        }
        ESP_ERROR_CHECK(esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY,
                                                        _mqtt_event_handler, nullptr));
        ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));
        s_initialized = true;
    }
}
