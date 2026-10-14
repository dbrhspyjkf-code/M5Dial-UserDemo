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
#include <string>
#include <LovyanGFX.hpp>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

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

                const bool is_absolute_url = picture_path.rfind("http://", 0) == 0 ||
                                             picture_path.rfind("https://", 0) == 0;
                const int written = is_absolute_url
                    ? snprintf(_url, sizeof(_url), "%s", picture_path.c_str())
                    : snprintf(_url, sizeof(_url), "%s%s", base_url, picture_path.c_str());
                if (written < 0 || written >= static_cast<int>(sizeof(_url)))
                {
                    ESP_LOGW(TAG, "album-art URL is too long");
                    return false;
                }

                esp_http_client_config_t config = {};
                config.url = _url;
                config.timeout_ms = 5000;
                config.crt_bundle_attach = esp_crt_bundle_attach;
                config.buffer_size = 4096;
                config.buffer_size_tx = 512;
                _client = esp_http_client_init(&config);
                if (_client == nullptr)
                {
                    ESP_LOGW(TAG, "could not create album-art client");
                    return false;
                }

                char authorization[512];
                snprintf(authorization, sizeof(authorization), "Bearer %s", token);
                esp_http_client_set_header(_client, "Authorization", authorization);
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
                return true;
            }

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
            }

            int32_t tell() override { return _position; }

        private:
            static constexpr const char* TAG = "album_art";
            esp_http_client_handle_t _client = nullptr;
            char _url[384] = {};
            int32_t _position = 0;
    };
}
