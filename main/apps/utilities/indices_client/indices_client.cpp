/**
 * @file indices_client.cpp
 */
#include "indices_client.h"
#include <cstdio>
#include <cstring>
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"

namespace INDICES_CLIENT
{
    static const char* TAG = "indices_client";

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

    IndicesInfo get_indices(const char* base_url)
    {
        IndicesInfo result;

        char url[160];
        snprintf(url, sizeof(url), "%s/api/stocks/indices", base_url);

        ResponseBuffer resp_buf;
        resp_buf.len = 0;
        resp_buf.data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 8000; /* 服务端有 60s 缓存, 正常即时返回 */
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_indices failed: err=%d status=%d", err, status);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_indices: JSON parse failed");
            return result;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        if (cJSON_IsTrue(ok))
        {
            cJSON* items = cJSON_GetObjectItem(root, "items");
            if (cJSON_IsArray(items))
            {
                result.items.reserve(cJSON_GetArraySize(items));
                cJSON* it = nullptr;
                cJSON_ArrayForEach(it, items)
                {
                    IndexItem item;
                    cJSON* name = cJSON_GetObjectItem(it, "name");
                    cJSON* price = cJSON_GetObjectItem(it, "price");
                    cJSON* pct = cJSON_GetObjectItem(it, "pct");
                    if (!cJSON_IsString(name) || !cJSON_IsString(price))
                        continue;
                    item.name = name->valuestring;
                    item.price = price->valuestring;
                    item.pct = cJSON_IsNumber(pct) ? (float)pct->valuedouble : 0.0f;
                    cJSON* group = cJSON_GetObjectItem(it, "group");
                    if (cJSON_IsString(group))
                        item.group = group->valuestring;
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
