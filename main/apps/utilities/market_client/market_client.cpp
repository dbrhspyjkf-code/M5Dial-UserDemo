/**
 * @file market_client.cpp
 */
#include "market_client.h"
#include <cstdio>
#include <cstring>
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"

namespace MARKET_CLIENT
{
    static const char* TAG = "market_client";

    struct ResponseBuffer
    {
        char data[1024];
        int len = 0;
    };

    static esp_err_t _http_event_handler(esp_http_client_event_t* evt)
    {
        if (evt->event_id == HTTP_EVENT_ON_DATA)
        {
            auto* buf = (ResponseBuffer*)evt->user_data;
            int space = (int)sizeof(buf->data) - buf->len - 1;
            int copy_len = evt->data_len < space ? evt->data_len : space;
            if (copy_len > 0)
            {
                memcpy(buf->data + buf->len, evt->data, copy_len);
                buf->len += copy_len;
                buf->data[buf->len] = '\0';
            }
        }
        return ESP_OK;
    }

    MarketInfo get_market(const char* base_url)
    {
        MarketInfo result;

        char url[128];
        snprintf(url, sizeof(url), "%s/api/market/overview", base_url);

        ResponseBuffer resp_buf;
        resp_buf.len = 0;
        resp_buf.data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 15000; /* 服务端 60s 缓存, 常规即时返回;
                                      缓存过期时腾讯+gate.io 冷拉 ~3s */
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_market failed: err=%d status=%d", err, status);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_market: JSON parse failed");
            return result;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        if (cJSON_IsTrue(ok))
        {
            cJSON* items = cJSON_GetObjectItem(root, "items");
            if (cJSON_IsArray(items))
            {
                cJSON* it = nullptr;
                cJSON_ArrayForEach(it, items)
                {
                    MarketItem item;
                    cJSON* name = cJSON_GetObjectItem(it, "name");
                    cJSON* value = cJSON_GetObjectItem(it, "value");
                    cJSON* chg = cJSON_GetObjectItem(it, "chg");
                    if (!cJSON_IsString(name) || !cJSON_IsString(value))
                        continue;
                    item.name = name->valuestring;
                    item.value = value->valuestring;
                    item.chg = cJSON_IsNumber(chg) ? (float)chg->valuedouble : 0.0f;
                    result.items.push_back(item);
                }
                if (!result.items.empty())
                    result.ok = true;
            }
        }

        cJSON_Delete(root);
        return result;
    }
}
