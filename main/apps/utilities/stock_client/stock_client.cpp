/**
 * @file stock_client.cpp
 */
#include "stock_client.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"

namespace STOCK_CLIENT
{
    static const char* TAG = "stock_client";

    struct ResponseBuffer
    {
        char* data;
        int len;
        int capacity;
    };

    static esp_err_t _http_event_handler(esp_http_client_event_t* evt)
    {
        if (evt->event_id == HTTP_EVENT_ON_DATA)
        {
            auto* buf = (ResponseBuffer*)evt->user_data;
            int space = buf->capacity - buf->len - 1;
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

    std::vector<StockItem> get_quotes(const char* base_url, const char* codes_csv)
    {
        std::vector<StockItem> result;

        if (codes_csv == nullptr || codes_csv[0] == '\0')
            return result;

        char url[192];
        snprintf(url, sizeof(url), "%s/api/stocks/quotes?codes=%s", base_url, codes_csv);

        /* 20 只 × ~50B ≈ 1KB, 栈上静态容量即可 */
        const int BUF_CAPACITY = 2048;
        char buf[BUF_CAPACITY];
        ResponseBuffer resp_buf;
        resp_buf.data = buf;
        resp_buf.len = 0;
        resp_buf.capacity = BUF_CAPACITY;
        buf[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 4000; /* 腾讯行情轻量, 服务端有 2s 缓存;
                                     2s 轮询节奏下失败保旧值即可 */
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_quotes failed: err=%d status=%d", err, status);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_quotes: JSON parse failed");
            return result;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        cJSON* items = cJSON_GetObjectItem(root, "items");
        if (cJSON_IsTrue(ok) && cJSON_IsArray(items))
        {
            cJSON* it = nullptr;
            cJSON_ArrayForEach(it, items)
            {
                StockItem stock;
                cJSON* code = cJSON_GetObjectItem(it, "code");
                cJSON* price = cJSON_GetObjectItem(it, "price");
                cJSON* chg = cJSON_GetObjectItem(it, "chg");
                cJSON* pchg = cJSON_GetObjectItem(it, "pchg");
                if (!cJSON_IsString(code))
                    continue;
                stock.code = code->valuestring;
                if (cJSON_IsNumber(price)) stock.price = (float)price->valuedouble;
                if (cJSON_IsNumber(chg)) stock.chg = (float)chg->valuedouble;
                if (cJSON_IsNumber(pchg)) stock.abs_chg = (float)pchg->valuedouble;
                result.push_back(stock);
            }
        }

        cJSON_Delete(root);
        return result;
    }

    std::vector<StockItem> get_portfolio(const char* base_url)
    {
        std::vector<StockItem> result;

        char url[128];
        snprintf(url, sizeof(url), "%s/api/stocks/portfolio", base_url);

        const int BUF_CAPACITY = 16384;
        ResponseBuffer resp_buf;
        resp_buf.data = (char*)malloc(BUF_CAPACITY);
        resp_buf.len = 0;
        resp_buf.capacity = BUF_CAPACITY;
        if (resp_buf.data == nullptr)
        {
            ESP_LOGE(TAG, "get_portfolio: malloc failed");
            return result;
        }
        resp_buf.data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 15000; /* 响应可达 ~12KB (含分析文本), 服务端
                                       缓存过期时组装要 ~5s; 5000ms 实测
                                       会刚好超时断连拿到 0 字节 */
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_portfolio failed: err=%d status=%d", err, status);
            free(resp_buf.data);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        free(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_portfolio: JSON parse failed");
            return result;
        }

        cJSON* items = cJSON_GetObjectItem(root, "items");
        if (cJSON_IsArray(items))
        {
            int count = cJSON_GetArraySize(items);
            for (int i = 0; i < count; i++)
            {
                cJSON* item = cJSON_GetArrayItem(items, i);
                if (item == nullptr) continue;

                StockItem stock;

                cJSON* code = cJSON_GetObjectItem(item, "code");
                if (cJSON_IsString(code)) stock.code = code->valuestring;

                cJSON* name = cJSON_GetObjectItem(item, "name");
                if (cJSON_IsString(name)) stock.name = name->valuestring;

                cJSON* price = cJSON_GetObjectItem(item, "price");
                if (cJSON_IsNumber(price)) stock.price = (float)price->valuedouble;

                cJSON* chg = cJSON_GetObjectItem(item, "chg");
                if (cJSON_IsNumber(chg)) stock.chg = (float)chg->valuedouble;

                /* Despite the name, the API's "pchg" field is the absolute
                   price change (yuan), not a percentage - confirmed in
                   hermes_mcp_server/main.py, where both data source paths
                   map "chg" to change_percent and "pchg" to change. */
                cJSON* pchg = cJSON_GetObjectItem(item, "pchg");
                if (cJSON_IsNumber(pchg)) stock.abs_chg = (float)pchg->valuedouble;

                result.push_back(stock);
            }
        }

        cJSON_Delete(root);
        return result;
    }
}
