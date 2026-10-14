/**
 * @file agenda_client.cpp
 */
#include "agenda_client.h"
#include <cstdio>
#include <cstring>
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"

namespace AGENDA_CLIENT
{
    static const char* TAG = "agenda_client";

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

    AgendaInfo get_agenda(const char* base_url)
    {
        AgendaInfo result;

        char url[128];
        snprintf(url, sizeof(url), "%s/agenda", base_url);

        ResponseBuffer resp_buf;
        resp_buf.len = 0;
        resp_buf.data[0] = '\0';

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = 15000; /* 服务端 /agenda 有后台缓存 (请求即
                                      时返回), 15s 只兜首次/缓存失效
                                      时的同步 CalDAV 拉取; 失败保旧
                                      值下次再拉 */
        config.event_handler = _http_event_handler;
        config.user_data = &resp_buf;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "get_agenda failed: err=%d status=%d", err, status);
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_agenda: JSON parse failed");
            return result;
        }

        cJSON* ok = cJSON_GetObjectItem(root, "ok");
        if (cJSON_IsTrue(ok))
        {
            cJSON* next = cJSON_GetObjectItem(root, "next");
            if (cJSON_IsObject(next))
            {
                cJSON* text = cJSON_GetObjectItem(next, "text");
                if (cJSON_IsString(text) && text->valuestring[0] != '\0')
                {
                    result.text = text->valuestring;
                    result.ok = true;
                }
                else
                {
                    /* 今天/明天没有行程或提醒 - 合法的空态 */
                    result.ok = true;
                }
            }
            else
            {
                /* next 为 null - 空态 */
                result.ok = true;
            }
        }

        cJSON_Delete(root);
        return result;
    }
}
