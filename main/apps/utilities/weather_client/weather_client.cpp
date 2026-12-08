/**
 * @file weather_client.cpp
 * @brief Direct public-network weather client (ip-api.com + api.open-meteo.com),
 *        modeled on cardputerzero oneapp.
 */
#include "weather_client.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"

namespace WEATHER_CLIENT
{
    static const char* TAG = "weather_client";

    /* Default fallback coordinates (matches cardputerzero oneapp WX_HOME). */
    static constexpr double DEFAULT_LAT = 22.5629;
    static constexpr double DEFAULT_LON = 114.1207;
    static constexpr const char* DEFAULT_CITY = "深圳";

    /* Geolocation refresh intervals (ms): 30 min when located, 5 min retry
       on failure (weather fetch continues immediately with fallback coords). */
    static constexpr uint32_t LOC_TTL_OK_MS = 30U * 60U * 1000U;
    static constexpr uint32_t LOC_TTL_RETRY_MS = 5U * 60U * 1000U;

    /* Minimum contiguous 8-bit heap required before attempting HTTPS fallback
       on no-PSRAM ESP32-S3. Plain HTTP needs only ~2 KB and is tried first. */
    static constexpr size_t TLS_MIN_LARGEST_BLOCK = 32768;

    struct ResponseBuffer
    {
        char data[1024];
        int len = 0;
    };

    struct LocationCache
    {
        double lat = DEFAULT_LAT;
        double lon = DEFAULT_LON;
        char city[32] = "深圳";
        bool located = false;
        bool attempted = false;
        uint32_t last_attempt_ms = 0;
    };

    /* Single caller (_data_worker_task): keep buffers in .bss to preserve task stack. */
    static ResponseBuffer s_resp_buf;
    static LocationCache s_loc;

    static uint32_t _now_ms()
    {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    }

    static esp_err_t _http_event_handler(esp_http_client_event_t* evt)
    {
        if (evt->event_id == HTTP_EVENT_ON_DATA)
        {
            auto* buf = static_cast<ResponseBuffer*>(evt->user_data);
            int space = static_cast<int>(sizeof(buf->data)) - buf->len - 1;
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

    /** One-shot GET into s_resp_buf. Returns HTTP status, or -1 on transport/init error. */
    static int _http_get(const char* url, int timeout_ms, bool tls, esp_err_t* out_err)
    {
        s_resp_buf.len = 0;
        s_resp_buf.data[0] = '\0';
        if (out_err != nullptr)
            *out_err = ESP_OK;

        esp_http_client_config_t config = {};
        config.url = url;
        config.method = HTTP_METHOD_GET;
        config.timeout_ms = timeout_ms;
        config.buffer_size = 512;
        config.buffer_size_tx = 512;
        config.user_agent = "M5Dial-Weather/1.0";
        config.event_handler = _http_event_handler;
        config.user_data = &s_resp_buf;
        if (tls)
            config.crt_bundle_attach = esp_crt_bundle_attach;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr)
        {
            if (out_err != nullptr)
                *out_err = ESP_ERR_NO_MEM;
            return -1;
        }

        esp_http_client_set_header(client, "Accept", "application/json");
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (out_err != nullptr)
            *out_err = err;
        return (err == ESP_OK) ? status : -1;
    }

    /** Refresh exit-IP geolocation via ip-api.com (same primary source as oneapp). */
    static void _refresh_location()
    {
        const uint32_t now = _now_ms();
        const uint32_t ttl = s_loc.located ? LOC_TTL_OK_MS : LOC_TTL_RETRY_MS;
        if (s_loc.attempted && (now - s_loc.last_attempt_ms) < ttl)
            return;

        s_loc.attempted = true;
        s_loc.last_attempt_ms = now;

        esp_err_t err = ESP_OK;
        int status = _http_get(
            "http://ip-api.com/json/?lang=zh-CN&fields=status,city,regionName,lat,lon",
            4000, false, &err);
        if (status != 200)
        {
            ESP_LOGW(TAG, "ip-api locate failed: err=%d status=%d (using %s %.4f,%.4f)",
                     (int)err, status, s_loc.city, s_loc.lat, s_loc.lon);
            return;
        }

        cJSON* root = cJSON_Parse(s_resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGW(TAG, "ip-api JSON parse failed");
            return;
        }

        cJSON* st = cJSON_GetObjectItem(root, "status");
        cJSON* lat = cJSON_GetObjectItem(root, "lat");
        cJSON* lon = cJSON_GetObjectItem(root, "lon");
        cJSON* city = cJSON_GetObjectItem(root, "city");
        if (cJSON_IsString(st) && strcmp(st->valuestring, "success") == 0 &&
            cJSON_IsNumber(lat) && cJSON_IsNumber(lon))
        {
            s_loc.lat = lat->valuedouble;
            s_loc.lon = lon->valuedouble;
            if (cJSON_IsString(city) && city->valuestring[0] != '\0')
                snprintf(s_loc.city, sizeof(s_loc.city), "%s", city->valuestring);
            else
                snprintf(s_loc.city, sizeof(s_loc.city), "%s", DEFAULT_CITY);
            s_loc.located = true;
            ESP_LOGI(TAG, "located: %s (%.4f, %.4f)", s_loc.city, s_loc.lat, s_loc.lon);
        }
        cJSON_Delete(root);
    }

    /* WMO weather code → Chinese description (same mapping as oneapp dash.py). */
    static const char* _wmo_code_zh(int code)
    {
        switch (code)
        {
            case 0: case 1: return "晴";
            case 2: return "多云";
            case 3: return "阴";
            case 45: case 48: return "雾";
            case 51: case 53: case 55: case 61: return "小雨";
            case 56: case 57: case 66: case 67: return "冻雨";
            case 63: return "中雨";
            case 65: return "大雨";
            case 71: return "小雪";
            case 73: return "中雪";
            case 75: return "大雪";
            case 77: return "雪粒";
            case 80: case 81: return "阵雨";
            case 82: return "强阵雨";
            case 85: case 86: return "阵雪";
            case 95: return "雷阵雨";
            case 96: case 99: return "雷雨";
            default: return "";
        }
    }

    static const char* _wmo_code_id(int code)
    {
        if (code == 0 || code == 1) return "sunny";
        if (code == 2) return "cloudy";
        if (code == 3) return "overcast";
        if (code == 45 || code == 48) return "fog";
        if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return "rainy";
        if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "snowy";
        if (code >= 95 && code <= 99) return "thunderstorm";
        return "";
    }

    WeatherInfo get_weather()
    {
        WeatherInfo result;

        _refresh_location();

        char url[192];
        snprintf(url, sizeof(url),
                 "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                 "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code",
                 s_loc.lat, s_loc.lon);

        esp_err_t err = ESP_OK;
        int status = _http_get(url, 8000, false, &err);

        /* Fallback to HTTPS only if plain HTTP did not return 200 and heap allows TLS. */
        if (status != 200)
        {
            const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
            ESP_LOGW(TAG, "open-meteo HTTP failed: err=%d status=%d (largest=%u)",
                     (int)err, status, static_cast<unsigned>(largest));
            if (largest >= TLS_MIN_LARGEST_BLOCK)
            {
                snprintf(url, sizeof(url),
                         "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                         "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code",
                         s_loc.lat, s_loc.lon);
                status = _http_get(url, 10000, true, &err);
            }
        }

        if (status != 200)
        {
            ESP_LOGE(TAG, "get_weather failed: err=%d status=%d free=%u largest=%u",
                     (int)err, status,
                     static_cast<unsigned>(esp_get_free_heap_size()),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            return result;
        }

        cJSON* root = cJSON_Parse(s_resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_weather: JSON parse failed (len=%d)", s_resp_buf.len);
            return result;
        }

        cJSON* cur = cJSON_GetObjectItem(root, "current");
        if (cJSON_IsObject(cur))
        {
            char num_buf[16];

            cJSON* temp = cJSON_GetObjectItem(cur, "temperature_2m");
            if (cJSON_IsNumber(temp))
            {
                snprintf(num_buf, sizeof(num_buf), "%.1f", temp->valuedouble);
                result.temp_c = num_buf;
            }

            cJSON* hum = cJSON_GetObjectItem(cur, "relative_humidity_2m");
            if (cJSON_IsNumber(hum))
            {
                snprintf(num_buf, sizeof(num_buf), "%d", static_cast<int>(lround(hum->valuedouble)));
                result.humidity = num_buf;
            }

            cJSON* feels = cJSON_GetObjectItem(cur, "apparent_temperature");
            if (cJSON_IsNumber(feels))
            {
                snprintf(num_buf, sizeof(num_buf), "%.1f", feels->valuedouble);
                result.feels_like_c = num_buf;
            }

            cJSON* wcode = cJSON_GetObjectItem(cur, "weather_code");
            if (cJSON_IsNumber(wcode))
            {
                result.condition = _wmo_code_zh(wcode->valueint);
                result.condition_code = _wmo_code_id(wcode->valueint);
            }
        }

        result.city = s_loc.city;
        result.ok = !result.temp_c.empty();

        cJSON_Delete(root);

        if (result.ok)
        {
            ESP_LOGI(TAG, "weather ok: %s %sC %s%% %s",
                     result.city.c_str(), result.temp_c.c_str(),
                     result.humidity.c_str(), result.condition.c_str());
        }
        else
        {
            ESP_LOGE(TAG, "get_weather: missing current.temperature_2m");
        }
        return result;
    }
}
