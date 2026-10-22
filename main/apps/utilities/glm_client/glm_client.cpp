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

    /* Vendor endpoint - only used when the LAN cache has nothing. */
    static const char* _UPSTREAM_URL =
        "https://open.bigmodel.cn/api/monitor/usage/quota/limit";

    /* The LAN cache answers in milliseconds; a couple of seconds is
       already a generous bound for a local aiohttp box. */
    static const int _CACHE_TIMEOUT_MS = 2000;
    static const int _UPSTREAM_TIMEOUT_MS = 10000;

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

    /** One-shot GET into buf. Returns the HTTP status, or -1 when the
     *  transport itself failed. auth == nullptr sends no Authorization. */
    static int _http_get(const char* url, const char* auth, ResponseBuffer* buf,
                         int timeout_ms, bool tls)
    {
        buf->len = 0;
        buf->data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = timeout_ms;
        config.event_handler = _http_event_handler;
        config.user_data = buf;
        if (tls) config.crt_bundle_attach = esp_crt_bundle_attach;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr)
            return -1;

        if (auth != nullptr)
            esp_http_client_set_header(client, "Authorization", auth);
        esp_http_client_set_header(client, "Accept", "application/json");

        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        return err == ESP_OK ? status : -1;
    }

    /** Pick which bucket a CREDIT_LIMIT entry belongs to.
     *
     *  The plan returns one entry per bucket and identifies them by
     *  (unit, number): unit 3 / number 5 is the 5h bucket, unit 6 /
     *  number 1 is the weekly bucket. The 5h entry carries no
     *  nextResetTime at all while that bucket is untouched, so
     *  classifying by "reset within 24h" misfiles it as weekly and makes
     *  an exhausted week look like full headroom. Fall back to the
     *  reset-distance heuristic only for an unknown bucket layout. */
    static WindowInfo* _pick_window(cJSON* item, long long now_ms,
                                    WindowInfo& win5h, WindowInfo& weekly)
    {
        cJSON* unit = cJSON_GetObjectItem(item, "unit");
        cJSON* number = cJSON_GetObjectItem(item, "number");
        if (cJSON_IsNumber(unit) && cJSON_IsNumber(number))
        {
            const int u = unit->valueint;
            const int n = number->valueint;
            if (u == 3 && n == 5) return &win5h;
            if (u == 6 && n == 1) return &weekly;
        }

        cJSON* rst = cJSON_GetObjectItem(item, "nextResetTime");
        long long reset_ms = cJSON_IsNumber(rst) ? (long long)rst->valuedouble : 0;
        bool is_short_window = reset_ms > 0 && (reset_ms - now_ms) < 24LL * 3600 * 1000;
        return is_short_window ? &win5h : &weekly;
    }

    static void _parse_window(cJSON* item, long long now_ms, WindowInfo& win5h, WindowInfo& weekly)
    {
        cJSON* type = cJSON_GetObjectItem(item, "type");
        if (!cJSON_IsString(type) || strcmp(type->valuestring, "CREDIT_LIMIT") != 0)
            return;

        WindowInfo* dst_ptr = _pick_window(item, now_ms, win5h, weekly);
        if (dst_ptr == nullptr || dst_ptr->present)
            return; /* keep the first window of each kind, like the widget */
        WindowInfo& dst = *dst_ptr;

        /* nextResetTime is epoch-ms and overflows int32 — read it as double.
           The 5h bucket leaves it absent until the bucket starts, so 0 here
           just means "no countdown to show". */
        cJSON* rst = cJSON_GetObjectItem(item, "nextResetTime");
        long long reset_ms = cJSON_IsNumber(rst) ? (long long)rst->valuedouble : 0;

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

    /** Vendor payload: full limits array (credits + both windows). */
    static QuotaInfo _parse_direct(const char* json)
    {
        QuotaInfo result;

        cJSON* root = cJSON_Parse(json);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "_parse_direct: JSON parse failed");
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

    /** LAN cache payload: {"ok":true,"remaining_pct":97,"level":"pro",
     *  "reset_ms":...,"cached_s":12} - the 5h window only. */
    static QuotaInfo _parse_cache(const char* json)
    {
        QuotaInfo result;

        cJSON* root = cJSON_Parse(json);
        if (root == nullptr)
        {
            ESP_LOGW(TAG, "_parse_cache: JSON parse failed");
            return result;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        if (!cJSON_IsTrue(ok))
        {
            cJSON* err = cJSON_GetObjectItem(root, "error");
            ESP_LOGW(TAG, "cache empty: %s",
                     cJSON_IsString(err) ? err->valuestring : "unknown");
            cJSON_Delete(root);
            return result;
        }

        cJSON* level = cJSON_GetObjectItem(root, "level");
        if (cJSON_IsString(level)) result.level = level->valuestring;

        cJSON* pct = cJSON_GetObjectItem(root, "remaining_pct");
        if (cJSON_IsNumber(pct))
        {
            int remaining = pct->valueint;
            if (remaining < 0) remaining = 0;
            if (remaining > 100) remaining = 100;

            WindowInfo& win = result.win5h;
            win.present = true;
            win.remaining_pct = remaining;
            win.used_pct = 100 - remaining;
            cJSON* rst = cJSON_GetObjectItem(root, "reset_ms");
            win.reset_epoch_ms = cJSON_IsNumber(rst) ? (long long)rst->valuedouble : 0;
            /* The cache carries no credits, so used/total/remaining stay 0
               and the GUI hides that line rather than showing "0 / 0". */
        }

        cJSON_Delete(root);
        result.ok = result.win5h.present;
        return result;
    }

    QuotaInfo get_quota(const char* base_url, const char* api_key)
    {
        ResponseBuffer buf;

        /* 1) LAN cache first: the box refreshes bigmodel every 5 minutes,
              so this path costs milliseconds instead of a 3-8s TLS
              handshake on the dial. */
        if (base_url != nullptr && base_url[0] != '\0')
        {
            char url[160];
            snprintf(url, sizeof(url), "%s/glm/quota", base_url);
            int status = _http_get(url, nullptr, &buf, _CACHE_TIMEOUT_MS, false);
            if (status == 200)
            {
                QuotaInfo cached = _parse_cache(buf.data);
                if (cached.ok)
                    return cached;
            }
            else
            {
                ESP_LOGW(TAG, "cache unreachable: status=%d", status);
            }
        }

        /* 2) Fall back to the vendor. This is also the only path that
              yields credits and the weekly window, both of which the LAN
              cache does not carry. */
        char auth[192];
        snprintf(auth, sizeof(auth), "Bearer %s", api_key);

        int status = _http_get(_UPSTREAM_URL, auth, &buf, _UPSTREAM_TIMEOUT_MS, true);
        if (status != 200)
        {
            ESP_LOGE(TAG, "get_quota failed: status=%d", status);
            return QuotaInfo();
        }

        return _parse_direct(buf.data);
    }
}
