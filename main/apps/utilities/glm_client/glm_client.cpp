/**
 * @file glm_client.cpp
 */
#include "glm_client.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"

namespace GLM_CLIENT
{
    static const char* TAG = "glm_client";

    struct ResponseBuffer
    {
        char data[2048];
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

    static void _parse_window(cJSON* item, long long now_ms, WindowInfo& win5h, WindowInfo& weekly)
    {
        cJSON* type = cJSON_GetObjectItem(item, "type");
        if (!cJSON_IsString(type) || strcmp(type->valuestring, "CREDIT_LIMIT") != 0)
            return;

        /* nextResetTime is epoch-ms and overflows int32 — read it as double */
        cJSON* rst = cJSON_GetObjectItem(item, "nextResetTime");
        long long reset_ms = cJSON_IsNumber(rst) ? (long long)rst->valuedouble : 0;
        bool is_short_window = reset_ms > 0 && (reset_ms - now_ms) < 24LL * 3600 * 1000;

        WindowInfo& dst = is_short_window ? win5h : weekly;
        if (dst.present)
            return; /* keep the first window of each kind, like the widget */

        cJSON* pct = cJSON_GetObjectItem(item, "percentage");
        int used_pct = cJSON_IsNumber(pct) ? pct->valueint : 0;
        if (used_pct < 0) used_pct = 0;
        if (used_pct > 100) used_pct = 100;

        cJSON* used = cJSON_GetObjectItem(item, "currentValue");
        cJSON* total = cJSON_GetObjectItem(item, "usage");
        cJSON* remaining = cJSON_GetObjectItem(item, "remaining");

        dst.present = true;
        dst.used_pct = used_pct;
        dst.remaining_pct = 100 - used_pct;
        dst.used = cJSON_IsNumber(used) ? used->valueint : 0;
        dst.total = cJSON_IsNumber(total) ? total->valueint : 0;
        dst.remaining = cJSON_IsNumber(remaining) ? remaining->valueint : 0;
        dst.reset_epoch_ms = reset_ms;
    }

    QuotaInfo get_quota(const char* api_key)
    {
        QuotaInfo result;

        char auth[192];
        snprintf(auth, sizeof(auth), "Bearer %s", api_key);

        ResponseBuffer resp_buf;
        resp_buf.len = 0;
        resp_buf.data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = "https://open.bigmodel.cn/api/monitor/usage/quota/limit";
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 10000;
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;
        config.crt_bundle_attach = esp_crt_bundle_attach;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_http_client_set_header(client, "Authorization", auth);
        esp_http_client_set_header(client, "Accept", "application/json");
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_quota failed: err=%d status=%d", err, status);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_quota: JSON parse failed");
            return result;
        }

        cJSON* success = cJSON_GetObjectItem(root, "success");
        cJSON* data = cJSON_GetObjectItem(root, "data");
        if (!cJSON_IsTrue(success) || !cJSON_IsObject(data))
        {
            cJSON_Delete(root);
            return result;
        }

        cJSON* level = cJSON_GetObjectItem(data, "level");
        if (cJSON_IsString(level)) result.level = level->valuestring;

        long long now_ms = (long long)time(nullptr) * 1000;
        cJSON* limits = cJSON_GetObjectItem(data, "limits");
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, limits)
        {
            _parse_window(item, now_ms, result.win5h, result.weekly);
        }

        cJSON_Delete(root);
        result.ok = result.win5h.present || result.weekly.present;
        return result;
    }
}
