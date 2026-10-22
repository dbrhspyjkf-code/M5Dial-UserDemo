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
    /* Must hold the sharpest rendition we ask for: Apple 240x240 is ~21.3 KB
       (measured 2026-10-22). QQ's next usable rendition is R300x300 at
       ~25.8 KB, which does not fit here, so QQ falls back to R150 in that
       case. Kept at 24 KB so the static buffer does not eat the heap other
       apps need for TLS handshakes. */
    constexpr size_t HTTPS_STAGE_BYTES = 24 * 1024;
    constexpr bool STAGE_FITS_QQ300 = HTTPS_STAGE_BYTES >= 26 * 1024;

    class Stream final : public lgfx::DataWrapper
    {
        public:
            ~Stream() override { close(); }

            bool begin(const char* base_url, const char* token, const std::string& picture_path,
                       bool small = false)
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
                // QQ Music's cover CDN. It answers plain HTTP and serves the
                // same art in fixed renditions encoded in the file name
                // (T002R500x500M000...jpg), so any "R<w>x<h>" is rewritten to
                // R300x300 (or R150x150 when the staging buffer cannot hold
                // R300): visibly sharper than the old R150, verified
                // 2026-10-22. Matching
                // the whole host (not just /music/photo_new/) also covers
                // http:// URLs and the y.gtimg.cn alias.
                const bool qq_cdn = picture.find("y.qq.com/") != std::string::npos ||
                                    picture.find("y.gtimg.cn/") != std::string::npos;
                if (qq_cdn)
                {
                    if (picture.rfind("https://", 0) == 0)
                    {
                        picture.replace(0, 8, "http://");
                    }
                    size_t pos = 0;
                    while ((pos = picture.find('R', pos)) != std::string::npos)
                    {
                        size_t digits = 0;
                        while (pos + 1 + digits < picture.size() &&
                               picture[pos + 1 + digits] >= '0' &&
                               picture[pos + 1 + digits] <= '9')
                        {
                            ++digits;
                        }
                        const size_t x_pos = pos + 1 + digits;
                        if (digits == 0 || x_pos >= picture.size() || picture[x_pos] != 'x')
                        {
                            ++pos;
                            continue;
                        }
                        size_t height_digits = 0;
                        while (x_pos + 1 + height_digits < picture.size() &&
                               picture[x_pos + 1 + height_digits] >= '0' &&
                               picture[x_pos + 1 + height_digits] <= '9')
                        {
                            ++height_digits;
                        }
                        if (height_digits == 0)
                        {
                            ++pos;
                            continue;
                        }
                        const size_t length = (x_pos + 1 + height_digits) - pos;
                        // QQ only ships fixed renditions (R150/R300/R500/...);
                        // R240 answers 404, so take R300 and let the affine
                        // scaler pull it down to 240.
                        picture.replace(pos, length,
                                        (small || !STAGE_FITS_QQ300) ? "R150x150" : "R300x300");
                        pos += 8;
                    }
                }

                // Apple's artwork CDN serves any rendition from the same
                // path (.../1000x1000bb.jpg). Music Assistant's iTunes
                // artwork provider fills entity_picture with the 1000x1000
                // original: ~220 KB, which the 16 KB HTTPS staging buffer
                // rejects outright, and whose decode also wants a work
                // buffer proportional to its width. Ask for 150x150
                // (11-12 KB, verified 2026-10-22) - still enough to fill
                // the 240x240 darkened background, same trade-off as the QQ
                // rewrite above. Without this the Sonos page showed no cover
                // once MA switched to Apple artwork.
                if (picture.find("mzstatic.com/image/thumb/") != std::string::npos)
                {
                    const size_t slash = picture.rfind('/');
                    if (slash != std::string::npos)
                    {
                        const std::string tail = picture.substr(slash + 1);
                        constexpr const char* kSuffix = "bb.jpg";
                        constexpr size_t kSuffixLen = 6;
                        if (tail.find('x') != std::string::npos &&
                            tail.size() > kSuffixLen &&
                            tail.compare(tail.size() - kSuffixLen, kSuffixLen,
                                         kSuffix) == 0)
                        {
                            picture.erase(slash + 1);
                            // 240 matches the canvas 1:1 (sharp, ~21 KB);
                            // the 150 rendition (~8-10 KB) is the retry for a
                            // link that keeps dropping the bigger payload.
                            picture += small ? "150x150bb.jpg" : "240x240bb.jpg";
                        }
                    }

                    // Apple's thumbnail CDN also answers plain HTTP with no
                    // redirect (verified 2026-10-22: http .../150x150bb.jpg ->
                    // 200, 8.7 KB). Skipping TLS removes the handshake that
                    // failed with status -1 on this device's fragmented heap
                    // and lets the cover stream-decode with no staging buffer.
                    if (picture.rfind("https://", 0) == 0)
                    {
                        picture.replace(0, 8, "http://");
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

                ESP_LOGI(TAG, "cover url: %s", _url);
                esp_http_client_config_t config = {};
                config.url = _url;
                config.timeout_ms = 1500;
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

                // On a weak link esp_http_client_read can come back empty
                // between TCP segments. Returning 0 there made tjpgd treat it
                // as end-of-file and the decode failed mid-image, so retry a
                // few times before declaring EOF.
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    const int received = esp_http_client_read(
                        _client, reinterpret_cast<char*>(buffer), length);
                    if (received > 0)
                    {
                        _position += received;
                        return received;
                    }
                    if (esp_http_client_is_complete_data_received(_client))
                    {
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
                return 0;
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
        constexpr uint32_t ART_TASK_STACK = 6144;

        // The firmware runs without PSRAM: everything shares ~300 KB of
        // internal DRAM with WiFi, and the runtime heap fragments down to
        // ~8 KB largest free block (measured 2026-10-17 inside the Sonos
        // poll loop). Strategies per transport (see fetch_draw_task):
        //   http  -> stream-decode, only ~4 KB transient decoder workspace
        //   https -> download into a reserved staging buffer, close the
        //            TLS client (13+ KB dynamic RX buffers), then decode

        /* The HTTPS staging buffer. Reserved once and kept: the runtime heap
           fragments down to a few KB inside the poll loop, which is why a
           lazily attempted malloc logged "no https staging buffer" and every
           cover failed (2026-10-22). reserve() is called at boot while the
           heap is still one contiguous block. */
        inline uint8_t* staging(size_t* capacity)
        {
            /* Link-time storage (.bss), NOT heap: reserving 32 KB on the heap
               shrank the contiguous block enough that `new AppSonos` (whose
               GUI alone carries a 12.9 KB restore buffer) threw bad_alloc and
               aborted from the launcher (2026-10-22). A static array is
               contiguous by construction and never fragments. */
            static uint8_t stage[HTTPS_STAGE_BYTES];
            *capacity = sizeof(stage);
            return stage;
        }

        struct FetchDrawJob
        {
            lgfx::LGFXBase* gfx;
            const char* base_url;
            const char* token;
            const std::string* picture_path;
            TaskHandle_t caller;
            bool small;
            bool ok;
        };

        /* One fetch+decode attempt. Returns true only when the artwork was
           decoded onto the canvas. */
        inline bool fetch_draw_once(FetchDrawJob* job)
        {
            bool ok = false;
            {
                Stream stream;
                if (!stream.begin(job->base_url, job->token, *job->picture_path, job->small))
                {
                    return false;
                }

                if (!stream.is_tls())
                {
                    // Plain HTTP. Small CDN renditions (~9 KB) are buffered in
                    // the boot-reserved staging buffer and decoded from memory:
                    // a single short read on a slow link used to abort the
                    // streaming decode, leaving a cover that never appeared.
                    // Only payloads that do not fit (the ~200 KB LAN proxy
                    // original) are still streamed into the decoder.
                    size_t stage_size = 0;
                    uint8_t* stage = staging(&stage_size);
                    const int64_t content_length = stream.content_length();
                    bool buffered = false;
                    const bool known_fits = content_length > 0 &&
                        static_cast<size_t>(content_length) <= stage_size;
                    // Chunked responses (no Content-Length) are buffered too:
                    // reading to EOF is as cheap and avoids the streaming
                    // decode that failed on the first attempt of every track.
                    if (stage != nullptr && (known_fits || content_length <= 0))
                    {
                        const int limit = known_fits
                            ? static_cast<int>(content_length)
                            : static_cast<int>(stage_size);
                        int total = 0;
                        while (total < limit)
                        {
                            const int got = stream.read(stage + total,
                                                        static_cast<uint32_t>(limit - total));
                            if (got <= 0)
                            {
                                break;
                            }
                            total += got;
                        }
                        stream.close();
                        buffered = true;
                        const bool complete = known_fits ? total == limit
                                                         : total > 0 && total < limit;
                        if (complete)
                        {
                            ok = job->gfx->drawJpg(stage, total, 0, 0, 240, 240, 0, 0,
                                                   -1.0f, -1.0f);
                        }
                        else
                        {
                            ESP_LOGW("album_art", "short http cover: %d bytes", total);
                        }
                    }
                    if (!buffered)
                    {
                        ok = job->gfx->drawJpg(&stream, 0, 0, 240, 240, 0, 0,
                                               -1.0f, -1.0f);
                    }
                    if (!ok)
                    {
                        ESP_LOGW("album_art", "streaming decode failed");
                    }
                }
                else
                {
                    // HTTPS: the TLS live-set (13+ KB dynamic RX buffers,
                    // measured 2026-10-17) must not coexist with the JPEG
                    // decoder. Download fully into the boot-reserved staging
                    // buffer, close the client, then decode from memory.
                    size_t stage_size = 0;
                    uint8_t* stage = detail::staging(&stage_size);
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
                            ok = job->gfx->drawJpg(stage, total,
                                                   0, 0, 240, 240, 0, 0,
                                                   -1.0f, -1.0f);
                        }
                        if (!ok)
                        {
                            ESP_LOGW("album_art", "https decode failed: total=%d",
                                     total);
                        }
                    }
                }
            }
            return ok;
        }

        inline void fetch_draw_task(void* raw)
        {
            FetchDrawJob* job = static_cast<FetchDrawJob*>(raw);
            job->ok = false;

            // The first HTTPS attempt after entering a player or changing
            // track often dies with status -1: the TLS client cannot get its
            // RX buffer on the freshly fragmented heap. That failure path
            // closes the connection and releases it, so an immediate second
            // attempt succeeds (verified 2026-10-22: attempt 1 -> -1 at
            // t+0.5s, attempt 2 -> "album art rendered" at t+3s). Retrying
            // inside the task turns that 3 s blank into ~150 ms.
            // One attempt per call: each attempt can stall for `timeout_ms`,
            // and the app now cycles through renditions across polls instead
            // of burning three timeouts back to back (2026-10-22).
            job->ok = fetch_draw_once(job);
            if (!job->ok)
            {
                ESP_LOGW("album_art", "artwork unavailable after retry");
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
    /**
     * @brief Reserve the HTTPS cover staging buffer while the heap is still
     * contiguous. Call once at boot (before WiFi/services fragment it).
     *
     * @return bytes reserved, 0 if even the smallest block failed.
     */
    /**
     * @brief The static cover staging buffer, exposed so the player GUI can
     * reuse it as its region-restore scratch space.
     *
     * The two uses never overlap: staging is only written while a cover is
     * being fetched (the caller blocks in draw_via_app_cpu), and the restore
     * buffer is only used while rendering a frame. Sharing them saves the
     * player 12.9 KB of heap, which this device cannot reliably allocate
     * after fragmentation (2026-10-22).
     */
    inline uint8_t* staging_buffer(size_t* bytes)
    {
        size_t capacity = 0;
        uint8_t* buffer = detail::staging(&capacity);
        *bytes = capacity;
        return buffer;
    }

    inline size_t reserve_staging()
    {
        // Storage is static now; this only reports it (kept so the boot log
        // and existing callers stay meaningful).
        size_t capacity = 0;
        detail::staging(&capacity);
        return capacity;
    }

    inline bool draw_via_app_cpu(lgfx::LGFXBase* gfx, const char* base_url,
                                 const char* token, const std::string& picture_path,
                                 bool small = false)
    {
        detail::FetchDrawJob job{gfx, base_url, token, &picture_path,
                                 xTaskGetCurrentTaskHandle(), small, false};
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
