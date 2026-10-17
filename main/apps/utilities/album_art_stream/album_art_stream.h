/**
 * @brief Authenticated, streaming album-art reader for LovyanGFX JPEG decode.
 *
 * Keeps compressed and decoded artwork out of internal RAM: callers pass this
 * directly to drawJpg(). The certificate bundle remains enabled for external
 * HTTPS entity_picture URLs.
 */
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <LovyanGFX.hpp>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace ALBUM_ART
{
    class Stream final : public lgfx::DataWrapper
    {
        public:
            ~Stream() override { close(); }

            bool begin(const char* base_url, const char* token, const std::string& picture_path)
            {
                close();
                if (picture_path.empty())
                {
                    return false;
                }

                std::string picture = picture_path;
                // QQ Music's cover CDN serves the same art in fixed
                // renditions and answers plain HTTP. The default 500x500
                // is ~130 KB - far beyond what this PSRAM-less firmware can
                // stage in internal RAM - and the HTTPS fetch drags a
                // 13+ KB mbedtls dynamic RX buffer into an already
                // fragmented heap. 150x150 JPEGs are ~14 KB and still
                // fill the 240x240 darkened background (verified 2026-10-17:
                // http://y.qq.com R150x150 -> 200, 14 KB).
                if (picture.rfind("https://y.qq.com/music/photo_new/", 0) == 0)
                {
                    picture.replace(0, 8, "http://");
                    const char* renditions[] = {"R800x800", "R500x500", "R300x300"};
                    for (const char* rendition : renditions)
                    {
                        for (size_t pos = picture.find(rendition);
                             pos != std::string::npos;
                             pos = picture.find(rendition, pos + 1))
                        {
                            picture.replace(pos, strlen(rendition), "R150x150");
                        }
                    }
                }

                const bool is_absolute_url = picture.rfind("http://", 0) == 0 ||
                                             picture.rfind("https://", 0) == 0;
                const int written = is_absolute_url
                    ? snprintf(_url, sizeof(_url), "%s", picture.c_str())
                    : snprintf(_url, sizeof(_url), "%s%s", base_url, picture.c_str());
                if (written < 0 || written >= static_cast<int>(sizeof(_url)))
                {
                    ESP_LOGW(TAG, "album-art URL is too long");
                    return false;
                }

                esp_http_client_config_t config = {};
                config.url = _url;
                config.timeout_ms = 5000;
                config.crt_bundle_attach = esp_crt_bundle_attach;
                config.buffer_size = 2048;
                config.buffer_size_tx = 512;
                _client = esp_http_client_init(&config);
                if (_client == nullptr)
                {
                    ESP_LOGW(TAG, "could not create album-art client");
                    return false;
                }

                // Only send the Home Assistant token to the Home Assistant
                // origin. Absolute external URLs (e.g. Music Assistant ->
                // y.qq.com cover CDNs) must not receive it.
                const bool same_origin = !is_absolute_url ||
                    strncmp(_url, base_url, strlen(base_url)) == 0;
                if (same_origin)
                {
                    char authorization[512];
                    snprintf(authorization, sizeof(authorization), "Bearer %s", token);
                    esp_http_client_set_header(_client, "Authorization", authorization);
                }
                const esp_err_t err = esp_http_client_open(_client, 0);
                if (err != ESP_OK)
                {
                    ESP_LOGW(TAG, "album-art connection failed: %d", err);
                    close();
                    return false;
                }

                esp_http_client_fetch_headers(_client);
                if (esp_http_client_get_status_code(_client) != 200)
                {
                    ESP_LOGW(TAG, "album-art HTTP status: %d", esp_http_client_get_status_code(_client));
                    close();
                    return false;
                }
                _position = 0;
                _content_length = esp_http_client_get_content_length(_client);
                return true;
            }

            /* Compressed image size from the HTTP headers, or -1 when the
               server did not provide one. */
            int64_t content_length() const { return _content_length; }

            /* True when the built URL is HTTPS (TLS memory constraints
               apply - see fetch_draw_task). */
            bool is_tls() const { return strncmp(_url, "https://", 8) == 0; }

            int read(uint8_t* buffer, uint32_t length) override
            {
                if (_client == nullptr || length == 0)
                {
                    return 0;
                }

                const int received = esp_http_client_read(_client, reinterpret_cast<char*>(buffer), length);
                if (received > 0)
                {
                    _position += received;
                }
                return received > 0 ? received : 0;
            }

            int read(uint8_t* buffer, uint32_t maximum_length, uint32_t required_length) override
            {
                uint32_t received = 0;
                while (received < maximum_length)
                {
                    const int chunk = read(buffer + received, maximum_length - received);
                    if (chunk <= 0)
                    {
                        break;
                    }
                    received += static_cast<uint32_t>(chunk);
                    if (received >= required_length)
                    {
                        break;
                    }
                }
                return static_cast<int>(received);
            }

            void skip(int32_t offset) override
            {
                if (offset <= 0)
                {
                    return;
                }
                uint8_t discard[128];
                while (offset > 0)
                {
                    const uint32_t chunk = std::min<uint32_t>(sizeof(discard), offset);
                    const int received = read(discard, chunk);
                    if (received <= 0)
                    {
                        return;
                    }
                    offset -= received;
                }
            }

            bool seek(uint32_t offset) override
            {
                if (offset < static_cast<uint32_t>(_position))
                {
                    return false;
                }
                skip(static_cast<int32_t>(offset - _position));
                return offset == static_cast<uint32_t>(_position);
            }

            void close() override
            {
                if (_client != nullptr)
                {
                    esp_http_client_close(_client);
                    esp_http_client_cleanup(_client);
                    _client = nullptr;
                }
                _position = 0;
                _content_length = -1;
            }

            int32_t tell() override { return _position; }

        private:
            static constexpr const char* TAG = "album_art";
            esp_http_client_handle_t _client = nullptr;
            char _url[768] = {};
            int32_t _position = 0;
            int64_t _content_length = -1;
    };

    namespace detail
    {
        // Core 0 has no free CPU interrupt slots once ir_bridge takes its
        // RMT TX+RX channels at boot, so the first TLS RSA op on a core-0
        // task aborts with "Failed to allocate RSA interrupt" (verified
        // 2026-09-23 for DeepSeek and 2026-10-17 for Sonos album art; see
        // AGENT_HANDOFF). Run the whole cover fetch + JPEG decode on
        // APP_CPU (core 1), where interrupt allocation still succeeds.
        constexpr BaseType_t ART_APP_CPU = 1;
        constexpr uint32_t ART_TASK_STACK = 7168;

        // The firmware runs without PSRAM: everything shares ~300 KB of
        // internal DRAM with WiFi, and the runtime heap fragments down to
        // ~8 KB largest free block (measured 2026-10-17 inside the Sonos
        // poll loop). Strategies per transport (see fetch_draw_task):
        //   http  -> stream-decode, only ~4 KB transient decoder workspace
        //   https -> download into a reserved staging buffer, close the
        //            TLS client (13+ KB dynamic RX buffers), then decode
        constexpr size_t HTTPS_STAGE_BYTES = 16 * 1024;

        struct FetchDrawJob
        {
            lgfx::LGFXBase* gfx;
            const char* base_url;
            const char* token;
            const std::string* picture_path;
            TaskHandle_t caller;
            bool ok;
        };

        inline void fetch_draw_task(void* raw)
        {
            FetchDrawJob* job = static_cast<FetchDrawJob*>(raw);
            job->ok = false;
            {
                Stream stream;
                if (!stream.begin(job->base_url, job->token, *job->picture_path))
                {
                    xTaskNotifyGive(job->caller);
                    vTaskDelete(nullptr);
                    return;
                }

                if (!stream.is_tls())
                {
                    // Plain HTTP (LAN HA art, rewritten QQ covers): stream
                    // the JPEG straight into the decoder. No TLS live-set
                    // and no staging buffer - only the ~4 KB decoder
                    // workspace is transient, which even a fragmented heap
                    // can provide.
                    job->ok = job->gfx->drawJpg(&stream, 0, 0, 240, 240, 0, 0,
                                                -1.0f, -1.0f);
                    if (!job->ok)
                    {
                        ESP_LOGW("album_art", "streaming decode failed");
                    }
                }
                else
                {
                    // HTTPS: the TLS live-set (13+ KB dynamic RX buffers,
                    // measured 2026-10-17) must not coexist with the JPEG
                    // decoder. Download fully into a lazily reserved staging
                    // buffer, close the client, then decode from memory.
                    // The buffer is allocated once and kept: the fragmented
                    // runtime heap usually cannot satisfy it later.
                    static uint8_t* stage = nullptr;
                    static size_t stage_size = 0;
                    if (stage == nullptr)
                    {
                        size_t want = HTTPS_STAGE_BYTES;
                        while (want >= 8 * 1024)
                        {
                            stage = static_cast<uint8_t*>(malloc(want));
                            if (stage != nullptr)
                            {
                                stage_size = want;
                                break;
                            }
                            want /= 2;
                        }
                    }
                    const int64_t content_length = stream.content_length();
                    if (stage == nullptr)
                    {
                        ESP_LOGW("album_art", "no https staging buffer");
                    }
                    else if (content_length > 0 &&
                             static_cast<size_t>(content_length) > stage_size)
                    {
                        ESP_LOGW("album_art", "https cover too large: %lld > %u",
                                 static_cast<long long>(content_length),
                                 static_cast<unsigned>(stage_size));
                    }
                    else
                    {
                        int total = 0;
                        while (total < static_cast<int>(stage_size))
                        {
                            const int got = stream.read(stage + total,
                                                        stage_size - total);
                            if (got <= 0)
                            {
                                break;
                            }
                            total += got;
                        }
                        // Free the TLS client BEFORE decoding so the decoder
                        // allocation runs on a calm heap.
                        stream.close();
                        if (total > 0)
                        {
                            job->ok = job->gfx->drawJpg(stage, total,
                                                        0, 0, 240, 240, 0, 0,
                                                        -1.0f, -1.0f);
                        }
                        if (!job->ok)
                        {
                            ESP_LOGW("album_art", "https decode failed: total=%d",
                                     total);
                        }
                    }
                }
            }
            xTaskNotifyGive(job->caller);
            vTaskDelete(nullptr);
        }
    }

    /**
     * @brief Fetch and decode album art on APP_CPU (core 1), drawing it
     * straight onto `gfx` at 0,0 fitted to 240x240.
     *
     * Blocks the caller until the artwork is fetched, decoded and drawn
     * (or failed), so the canvas is never touched concurrently. If the
     * core-1 task cannot be spawned the call simply returns false.
     */
    inline bool draw_via_app_cpu(lgfx::LGFXBase* gfx, const char* base_url,
                                 const char* token, const std::string& picture_path)
    {
        detail::FetchDrawJob job{gfx, base_url, token, &picture_path,
                                 xTaskGetCurrentTaskHandle(), false};
        if (xTaskCreatePinnedToCore(detail::fetch_draw_task, "album_art",
                                    detail::ART_TASK_STACK, &job, 5, nullptr,
                                    detail::ART_APP_CPU) != pdPASS)
        {
            ESP_LOGW("album_art", "could not spawn core-1 art task");
            return false;
        }
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        return job.ok;
    }
}
