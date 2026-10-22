/**
 * @file ha_client.cpp
 */
#include "ha_client.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"


namespace HA_CLIENT
{
    static const char* TAG = "ha_client";
    static esp_http_client_handle_t s_client = nullptr;
    static SemaphoreHandle_t s_mutex = nullptr;
    static uint32_t s_last_call_ms = 0;

    /* HA (aiohttp) closes idle keep-alive connections after its own
       server-side timeout - comfortably under aiohttp's common ~75s
       default, so a connection this client hasn't used in a while is
       proactively closed and reconnected fresh instead of risking reuse
       of a socket the server has already dropped (that used to fail
       with ESP_ERR_HTTP_EAGAIN). Calls closer together than this (a
       poll loop, rapid volume/brightness changes) reuse the same
       connection and skip paying a new TCP handshake every time. */
    static const uint32_t HA_IDLE_CLOSE_MS = 20000;


    struct HttpResponseBuffer
    {
        char* data = nullptr;
        size_t capacity = 0;
        size_t len = 0;
        bool truncated = false;
    };

    struct ResponseBuffer : HttpResponseBuffer
    {
        char storage[2048] = {};

        ResponseBuffer()
        {
            data = storage;
            capacity = sizeof(storage);
        }
    };

    static esp_err_t _http_event_handler(esp_http_client_event_t* evt)
    {
        if (evt->event_id == HTTP_EVENT_ON_DATA)
        {
            auto* buf = static_cast<HttpResponseBuffer*>(evt->user_data);
            if (buf == nullptr || buf->data == nullptr || buf->capacity == 0)
            {
                return ESP_FAIL;
            }

            const size_t space = buf->capacity > buf->len ? buf->capacity - buf->len - 1 : 0;
            const size_t copy_len = evt->data_len < static_cast<int>(space) ? evt->data_len : space;
            if (copy_len > 0)
            {
                memcpy(buf->data + buf->len, evt->data, copy_len);
                buf->len += copy_len;
                buf->data[buf->len] = '\0';
            }
            if (copy_len < static_cast<size_t>(evt->data_len))
            {
                buf->truncated = true;
            }
        }
        return ESP_OK;
    }

    void init()
    {
        if (s_client != nullptr)
            return;

        s_mutex = xSemaphoreCreateMutex();

        esp_http_client_config_t config = {};
        config.url = "http://localhost/"; /* overwritten before every perform() */
        /* Home Assistant is on the same LAN - a healthy request completes
           in well under a second. Kept short so a stuck/slow request
           can't block an app's quit button (checked after any in-flight
           call returns) for longer than this. */
        config.timeout_ms = 2500;
        config.event_handler = _http_event_handler;

        s_client = esp_http_client_init(&config);
    }

    /**
     * @brief Perform one request on the shared, persistent client. Mutex
     * serializes every caller (RFID_SERVICE's background task and
     * whichever app is open both call into this).
     */
    static bool _perform(const char* base_url, const char* token, const char* path,
                         esp_http_client_method_t method, const char* body,
                         HttpResponseBuffer* resp_buf, int* status_out = nullptr)
    {
        xSemaphoreTake(s_mutex, portMAX_DELAY);

        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (s_last_call_ms != 0 && now_ms - s_last_call_ms > HA_IDLE_CLOSE_MS)
        {
            esp_http_client_close(s_client);
        }

        char url[256];
        snprintf(url, sizeof(url), "%s%s", base_url, path);

        resp_buf->len = 0;
        resp_buf->truncated = false;
        if (resp_buf->data != nullptr && resp_buf->capacity != 0)
        {
            resp_buf->data[0] = '\0';
        }

        esp_http_client_set_url(s_client, url);
        esp_http_client_set_method(s_client, method);
        esp_http_client_set_user_data(s_client, resp_buf);

        char auth_header[512];
        snprintf(auth_header, sizeof(auth_header), "Bearer %s", token);
        esp_http_client_set_header(s_client, "Authorization", auth_header);
        esp_http_client_set_header(s_client, "Content-Type", "application/json");

        if (body != nullptr)
        {
            esp_http_client_set_post_field(s_client, body, (int)strlen(body));
        }
        else
        {
            esp_http_client_set_post_field(s_client, nullptr, 0);
        }

        esp_err_t err = esp_http_client_perform(s_client);
        int status = esp_http_client_get_status_code(s_client);
        s_last_call_ms = now_ms;
        if (status_out != nullptr)
        {
            *status_out = status;
        }

        if (err != ESP_OK || status != 200)
        {
            /* Force a clean reconnect next time regardless of the idle
               check above - reusing a socket that just errored is
               asking for the same failure again immediately. */
            esp_http_client_close(s_client);
        }

        xSemaphoreGive(s_mutex);

        if (err != ESP_OK || status != 200)
        {
            ESP_LOGE(TAG, "%s failed: err=%d status=%d", path, err, status);
            return false;
        }
        return true;
    }

    MediaPlayerState get_state(const char* base_url, const char* token, const char* entity_id)
    {
        MediaPlayerState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf,
                      &result.http_status))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_state: JSON parse failed");
            return result;
        }

        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.state = state->valuestring;
        }

        cJSON* attributes = cJSON_GetObjectItem(root, "attributes");
        if (attributes != nullptr)
        {
            cJSON* title = cJSON_GetObjectItem(attributes, "media_title");
            if (cJSON_IsString(title))
            {
                result.title = title->valuestring;
            }

            cJSON* artist = cJSON_GetObjectItem(attributes, "media_artist");
            if (cJSON_IsString(artist))
            {
                result.artist = artist->valuestring;
            }

            cJSON* album_artist = cJSON_GetObjectItem(attributes, "media_album_artist");
            if (cJSON_IsString(album_artist))
            {
                result.album_artist = album_artist->valuestring;
            }

            cJSON* album = cJSON_GetObjectItem(attributes, "media_album_name");
            if (cJSON_IsString(album))
            {
                result.album = album->valuestring;
            }

            cJSON* entity_picture = cJSON_GetObjectItem(attributes, "entity_picture");
            if (cJSON_IsString(entity_picture))
            {
                result.entity_picture = entity_picture->valuestring;
            }

            cJSON* entity_picture_local = cJSON_GetObjectItem(attributes, "entity_picture_local");
            if (cJSON_IsString(entity_picture_local))
            {
                result.entity_picture_local = entity_picture_local->valuestring;
            }

            cJSON* media_position = cJSON_GetObjectItem(attributes, "media_position");
            if (cJSON_IsNumber(media_position))
            {
                result.media_position = (float)media_position->valuedouble;
            }

            cJSON* media_duration = cJSON_GetObjectItem(attributes, "media_duration");
            if (cJSON_IsNumber(media_duration))
            {
                result.media_duration = (float)media_duration->valuedouble;
            }

            cJSON* position_updated_at = cJSON_GetObjectItem(attributes, "media_position_updated_at");
            if (cJSON_IsString(position_updated_at))
            {
                result.media_position_updated_at = position_updated_at->valuestring;
            }

            cJSON* volume = cJSON_GetObjectItem(attributes, "volume_level");
            if (cJSON_IsNumber(volume))
            {
                result.volume = (float)volume->valuedouble;
            }

            cJSON* app_id = cJSON_GetObjectItem(attributes, "app_id");
            if (cJSON_IsString(app_id))
            {
                result.app_id = app_id->valuestring;
            }

            cJSON* source = cJSON_GetObjectItem(attributes, "source");
            if (cJSON_IsString(source))
            {
                result.source = source->valuestring;
            }

            cJSON* muted = cJSON_GetObjectItem(attributes, "is_volume_muted");
            if (cJSON_IsBool(muted))
            {
                result.muted = cJSON_IsTrue(muted);
            }
            else if (cJSON_IsString(muted) && muted->valuestring != nullptr)
            {
                result.muted = strcmp(muted->valuestring, "true") == 0;
            }

        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }

    // Measured 1.9 KB for a 44-item queue (the header carries only the
    // current/next item), so 4 KB leaves 2x headroom while keeping the heap
    // free for the 32 KB cover staging buffer.
    constexpr size_t MUSIC_ASSISTANT_QUEUE_RESPONSE_BYTES = 4096;
    /* Link-time storage: the 8 KB heap allocation used to fail on the
       fragmented heap ("insufficient memory for response"). Static .bss keeps
       it contiguous and leaves the heap for the app object. */
    static char s_queue_response[MUSIC_ASSISTANT_QUEUE_RESPONSE_BYTES];

    static cJSON* _find_music_assistant_player_response(cJSON* node, const char* entity_id,
                                                         int depth = 0)
    {
        if (node == nullptr || entity_id == nullptr || depth > 6)
        {
            return nullptr;
        }

        if (cJSON_IsObject(node))
        {
            cJSON* direct_match = cJSON_GetObjectItemCaseSensitive(node, entity_id);
            if (cJSON_IsObject(direct_match))
            {
                return direct_match;
            }
        }

        for (cJSON* child = node->child; child != nullptr; child = child->next)
        {
            if (cJSON* result = _find_music_assistant_player_response(child, entity_id, depth + 1))
            {
                return result;
            }
        }
        return nullptr;
    }

    static void _copy_queue_text(char* destination, size_t destination_bytes, cJSON* value)
    {
        if (destination == nullptr || destination_bytes == 0 || !cJSON_IsString(value))
        {
            return;
        }
        snprintf(destination, destination_bytes, "%s", value->valuestring);
    }

    size_t reserve_queue_buffer()
    {
        // Static storage; nothing to allocate.
        return MUSIC_ASSISTANT_QUEUE_RESPONSE_BYTES;
    }

    bool get_music_assistant_queue(const char* base_url, const char* token,
                                   const char* entity_id, MusicAssistantQueueResult& result)
    {
        result.clear();
        const uint32_t started_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        char* response_data = s_queue_response;
        const bool temporary = false;

        HttpResponseBuffer response;
        response.data = response_data;
        response.capacity = MUSIC_ASSISTANT_QUEUE_RESPONSE_BYTES;
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\"}", entity_id);
        const bool request_ok = _perform(base_url, token,
                                         "/api/services/music_assistant/get_queue?return_response",
                                         HTTP_METHOD_POST, body, &response);
        if (!request_ok)
        {
            if (temporary)
            {
                heap_caps_free(response_data);
            }
            return false;
        }
        if (response.truncated)
        {
            result.truncated = true;
            ESP_LOGW(TAG, "music assistant queue response exceeded %u bytes",
                     static_cast<unsigned>(MUSIC_ASSISTANT_QUEUE_RESPONSE_BYTES));
            if (temporary)
            {
                heap_caps_free(response_data);
            }
            return false;
        }

        cJSON* root = cJSON_Parse(response.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "music assistant queue: JSON parse failed");
            if (temporary)
            {
                heap_caps_free(response_data);
            }
            return false;
        }

        cJSON* player_response = _find_music_assistant_player_response(root, entity_id);
        // HA's get_queue returns the queue HEADER only: "items" is a count,
        // and item details are limited to current_item/next_item. Grab the
        // identity fields here; full item text comes from the MA server API.
        if (!cJSON_IsObject(player_response))
        {
            ESP_LOGE(TAG, "music assistant queue: entity response missing");
            cJSON_Delete(root);
            if (temporary)
            {
                heap_caps_free(response_data);
            }
            return false;
        }

        cJSON* queue_id = cJSON_GetObjectItemCaseSensitive(player_response, "queue_id");
        if (cJSON_IsString(queue_id) && queue_id->valuestring != nullptr)
        {
            snprintf(result.queue_id, sizeof(result.queue_id), "%s", queue_id->valuestring);
        }
        if (result.queue_id[0] == '\0')
        {
            ESP_LOGE(TAG, "music assistant queue: no queue_id in response");
            cJSON_Delete(root);
            if (temporary)
            {
                heap_caps_free(response_data);
            }
            return false;
        }

        cJSON* current_index = cJSON_GetObjectItemCaseSensitive(player_response, "current_index");
        if (cJSON_IsNumber(current_index))
        {
            result.current_index = current_index->valueint;
        }
        cJSON* items_count = cJSON_GetObjectItemCaseSensitive(player_response, "items");
        if (cJSON_IsNumber(items_count))
        {
            result.total_count = static_cast<uint16_t>(
                items_count->valueint > 65535 ? 65535 : items_count->valueint);
        }

        ESP_LOGI(TAG, "music assistant queue: queue_id found, current=%d, total=%u (%u ms)",
                 result.current_index, static_cast<unsigned>(result.total_count),
                 static_cast<unsigned>(static_cast<uint32_t>(esp_timer_get_time() / 1000) - started_ms));
        cJSON_Delete(root);
        if (temporary)
        {
            heap_caps_free(response_data);
        }
        result.ok = true;
        return true;
    }

    // Streaming walker for MA player_queues/items. Each queue item
    // serializes to ~25 KB of JSON (embedded media_item, images, metadata),
    // so a full queue is hundreds of KB: neither the body nor a cJSON tree
    // fits in internal RAM. Bytes are classified on the fly and only the
    // display fields are kept.
    struct MAItemsParser
    {
        MusicAssistantQueueResult* result = nullptr;
        bool saw_root_array = false;
        bool root_invalid = false;
        bool in_string = false;
        bool escaped = false;
        bool pending_string = false;
        char token[200] = {};
        size_t token_len = 0;
        int depth = 0;
        char key[24] = {};
        int key_depth = 0;
        bool inside_media = false;
        bool inside_artists = false;
        bool artist_done = false;
        char title[MUSIC_ASSISTANT_QUEUE_TITLE_BYTES] = {};
        char artist[MUSIC_ASSISTANT_QUEUE_ARTIST_BYTES] = {};
        char uri[MUSIC_ASSISTANT_QUEUE_URI_BYTES] = {};
        char fallback[MUSIC_ASSISTANT_QUEUE_TITLE_BYTES] = {};
        uint16_t seen_items = 0;
    };

    static void _ma_token_push(MAItemsParser& p, char c)
    {
        if (p.token_len + 1 < sizeof(p.token))
        {
            p.token[p.token_len++] = c;
            p.token[p.token_len] = '\0';
        }
    }

    static void _ma_store(char* destination, size_t destination_bytes,
                           const char* source, size_t length)
    {
        snprintf(destination, destination_bytes, "%.*s", static_cast<int>(length), source);
    }

    static void _ma_items_commit(MAItemsParser& p)
    {
        MusicAssistantQueueResult& result = *p.result;
        if (result.item_count < MUSIC_ASSISTANT_QUEUE_MAX_ITEMS)
        {
            MusicAssistantQueueItem& item = result.items[result.item_count++];
            if (p.title[0] != '\0')
            {
                memcpy(item.title, p.title, sizeof(item.title));
            }
            else if (p.fallback[0] != '\0')
            {
                memcpy(item.title, p.fallback, sizeof(item.title));
            }
            else
            {
                snprintf(item.title, sizeof(item.title), "(untitled)");
            }
            if (p.artist[0] != '\0')
            {
                memcpy(item.artist, p.artist, sizeof(item.artist));
            }
            if (p.uri[0] != '\0')
            {
                memcpy(item.uri, p.uri, sizeof(item.uri));
            }
        }
        ++p.seen_items;
        p.title[0] = '\0';
        p.artist[0] = '\0';
        p.uri[0] = '\0';
        p.fallback[0] = '\0';
        p.artist_done = false;
    }

    static void _ma_items_value(MAItemsParser& p)
    {
        if (p.inside_artists)
        {
            if (!p.artist_done &&
                ((p.key_depth == 3 && strcmp(p.key, "artists") == 0) ||
                 (p.key_depth == 5 && strcmp(p.key, "name") == 0)))
            {
                _ma_store(p.artist, sizeof(p.artist), p.token, p.token_len);
                p.artist_done = true;
            }
            return;
        }
        if (p.inside_media)
        {
            if (p.key_depth == 3 && strcmp(p.key, "name") == 0)
            {
                _ma_store(p.title, sizeof(p.title), p.token, p.token_len);
            }
            else if (p.key_depth == 3 && strcmp(p.key, "uri") == 0)
            {
                _ma_store(p.uri, sizeof(p.uri), p.token, p.token_len);
            }
        }
        else if (p.key_depth == 2 && strcmp(p.key, "name") == 0)
        {
            _ma_store(p.fallback, sizeof(p.fallback), p.token, p.token_len);
        }
    }

    static void _ma_items_feed(MAItemsParser& p, const char* data, size_t length)
    {
        for (size_t i = 0; i < length; ++i)
        {
            const char c = data[i];
            if (p.in_string)
            {
                if (p.escaped)
                {
                    p.escaped = false;
                    _ma_token_push(p, c);
                }
                else if (c == '\\')
                {
                    p.escaped = true;
                }
                else if (c == '"')
                {
                    p.in_string = false;
                    p.pending_string = true;
                }
                else
                {
                    _ma_token_push(p, c);
                }
                continue;
            }

            switch (c)
            {
                case '"':
                    p.token_len = 0;
                    p.token[0] = '\0';
                    p.in_string = true;
                    break;
                case ':':
                    if (p.pending_string)
                    {
                        snprintf(p.key, sizeof(p.key), "%.*s",
                                 static_cast<int>(sizeof(p.key) - 1), p.token);
                        p.key_depth = p.depth;
                    }
                    p.pending_string = false;
                    break;
                case '{':
                case '[':
                    if (p.pending_string)
                    {
                        p.pending_string = false;
                    }
                    if (p.depth == 0)
                    {
                        if (c == '[')
                        {
                            p.saw_root_array = true;
                        }
                        else
                        {
                            p.root_invalid = true;
                        }
                    }
                    ++p.depth;
                    if (c == '{' && p.depth == 3 && p.inside_media == false &&
                        p.key_depth == 2 && strcmp(p.key, "media_item") == 0)
                    {
                        p.inside_media = true;
                    }
                    if (c == '[' && p.key_depth == 3 && strcmp(p.key, "artists") == 0)
                    {
                        p.inside_artists = true;
                        p.artist_done = false;
                    }
                    break;
                case '}':
                case ']':
                    if (p.pending_string)
                    {
                        _ma_items_value(p);
                        p.pending_string = false;
                    }
                    --p.depth;
                    if (c == '}' && p.depth == 1)
                    {
                        _ma_items_commit(p);
                    }
                    if (p.depth < 3)
                    {
                        p.inside_media = false;
                    }
                    if (p.depth < 4)
                    {
                        p.inside_artists = false;
                    }
                    break;
                default:
                    if (c == ',' && p.pending_string)
                    {
                        _ma_items_value(p);
                        p.pending_string = false;
                    }
                    break;
            }
        }
    }

    bool get_music_assistant_queue_items(const char* ma_api_url, const char* ma_token,
                                         const char* queue_id, uint16_t offset,
                                         MusicAssistantQueueResult& result)
    {
        if (queue_id == nullptr || queue_id[0] == '\0')
        {
            return false;
        }

        const uint32_t started_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        cJSON* args = cJSON_CreateObject();
        cJSON* payload = cJSON_CreateObject();
        char* body = nullptr;
        bool ok = false;

        if (args == nullptr || payload == nullptr)
        {
            ESP_LOGE(TAG, "music assistant items: payload alloc failed");
            cJSON_Delete(args);
            cJSON_Delete(payload);
            return false;
        }
        cJSON_AddStringToObject(args, "queue_id", queue_id);
        cJSON_AddNumberToObject(args, "limit", MUSIC_ASSISTANT_QUEUE_MAX_ITEMS);
        cJSON_AddNumberToObject(args, "offset", offset);
        cJSON_AddStringToObject(payload, "message_id", "1");
        cJSON_AddStringToObject(payload, "command", "player_queues/items");
        cJSON_AddItemToObject(payload, "args", args);
        body = cJSON_PrintUnformatted(payload);
        cJSON_Delete(payload);
        if (body == nullptr)
        {
            return false;
        }

        char url[192];
        snprintf(url, sizeof(url), "%s/api", ma_api_url);
        esp_http_client_config_t config = {};
        config.url = url;
        config.timeout_ms = 6000;
        config.buffer_size = 4096;
        config.buffer_size_tx = 1024;
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr)
        {
            cJSON_free(body);
            return false;
        }

        char auth[512];
        snprintf(auth, sizeof(auth), "Bearer %s", ma_token);
        esp_http_client_set_header(client, "Authorization", auth);
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, body, static_cast<int>(strlen(body)));
        esp_http_client_set_method(client, HTTP_METHOD_POST);

        MAItemsParser parser;
        parser.result = &result;
        result.item_count = 0;
        result.limited = false;
        result.first_index = offset;

        const esp_err_t err = esp_http_client_open(client, static_cast<int>(strlen(body)));
        if (err == ESP_OK &&
            esp_http_client_write(client, body, static_cast<int>(strlen(body))) > 0)
        {
            esp_http_client_fetch_headers(client);
            if (esp_http_client_get_status_code(client) == 200)
            {
                char chunk[512];
                int received = 0;
                while ((received = esp_http_client_read(client, chunk, sizeof(chunk))) > 0)
                {
                    _ma_items_feed(parser, chunk, static_cast<size_t>(received));
                }
                if (parser.saw_root_array && !parser.root_invalid)
                {
                    result.limited = parser.seen_items > result.item_count ||
                                     result.total_count > result.item_count;
                    ESP_LOGI(TAG, "music assistant items: %u parsed of %u seen (%u ms)",
                             static_cast<unsigned>(result.item_count),
                             static_cast<unsigned>(parser.seen_items),
                             static_cast<unsigned>(static_cast<uint32_t>(esp_timer_get_time() / 1000) - started_ms));
                    ok = true;
                }
                else
                {
                    ESP_LOGE(TAG, "music assistant items: unexpected response shape");
                }
            }
            else
            {
                ESP_LOGE(TAG, "music assistant items: HTTP status %d",
                         esp_http_client_get_status_code(client));
            }
        }
        else
        {
            ESP_LOGE(TAG, "music assistant items: request failed: %d", err);
        }

        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        cJSON_free(body);
        return ok;
    }

    bool play_music_assistant_index(const char* ma_api_url, const char* ma_token,
                                    const char* queue_id, int queue_index)
    {
        if (queue_id == nullptr || queue_id[0] == '\0')
        {
            return false;
        }

        cJSON* args = cJSON_CreateObject();
        cJSON* payload = cJSON_CreateObject();
        char* body = nullptr;
        char* response_data = nullptr;
        bool ok = false;

        if (args == nullptr || payload == nullptr)
        {
            goto cleanup;
        }
        cJSON_AddStringToObject(args, "queue_id", queue_id);
        cJSON_AddNumberToObject(args, "index", queue_index);
        cJSON_AddStringToObject(payload, "message_id", "1");
        cJSON_AddStringToObject(payload, "command", "player_queues/play_index");
        cJSON_AddItemToObject(payload, "args", args);
        args = nullptr;
        body = cJSON_PrintUnformatted(payload);
        if (body == nullptr)
        {
            goto cleanup;
        }

        {
            /* MA's response headers exceed the shared client's default RX
               buffer ("Buffer length is small to fit all the headers"), so
               this one-shot call gets its own roomier client. */
            char url[192];
            snprintf(url, sizeof(url), "%s/api", ma_api_url);
            esp_http_client_config_t config = {};
            config.url = url;
            config.timeout_ms = 6000;
            config.buffer_size = 4096;
            config.buffer_size_tx = 1024;
            esp_http_client_handle_t client = esp_http_client_init(&config);
            if (client == nullptr)
            {
                goto cleanup;
            }
            char auth[512];
            snprintf(auth, sizeof(auth), "Bearer %s", ma_token);
            esp_http_client_set_header(client, "Authorization", auth);
            esp_http_client_set_header(client, "Content-Type", "application/json");
            esp_http_client_set_post_field(client, body, (int)strlen(body));
            esp_http_client_set_method(client, HTTP_METHOD_POST);
            const int body_len = (int)strlen(body);
            const esp_err_t err = esp_http_client_open(client, body_len);
            bool request_ok = false;
            if (err == ESP_OK && esp_http_client_write(client, body, body_len) > 0)
            {
                esp_http_client_fetch_headers(client);
                if (esp_http_client_get_status_code(client) == 200)
                {
                    response_data = static_cast<char*>(
                        heap_caps_malloc(1024, MALLOC_CAP_8BIT));
                    if (response_data != nullptr)
                    {
                        int received = 0;
                        size_t total = 0;
                        while (total + 1 < 1024 &&
                               (received = esp_http_client_read(client,
                                   response_data + total, 1024 - 1 - total)) > 0)
                        {
                            total += static_cast<size_t>(received);
                        }
                        response_data[total] = '\0';
                        cJSON* root = total > 0 ? cJSON_Parse(response_data) : nullptr;
                        const bool has_error = root != nullptr &&
                            cJSON_GetObjectItemCaseSensitive(root, "error") != nullptr;
                        if (root != nullptr)
                        {
                            cJSON_Delete(root);
                        }
                        request_ok = !has_error;
                    }
                    else
                    {
                        request_ok = true; /* accepted; body unavailable */
                    }
                }
            }
            else if (err != ESP_OK)
            {
                ESP_LOGE(TAG, "music assistant play_index: open failed: %d", err);
            }
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            if (!request_ok)
            {
                goto cleanup;
            }
        }
        ok = true;

    cleanup:
        if (args != nullptr)
        {
            cJSON_Delete(args);
        }
        if (body != nullptr)
        {
            cJSON_free(body);
        }
        if (payload != nullptr)
        {
            cJSON_Delete(payload);
        }
        if (response_data != nullptr)
        {
            heap_caps_free(response_data);
        }
        return ok;
    }

    void log_media_player_entities(const char* base_url, const char* token)
    {
        // TEMPORARY diagnostic for picking SONOS_MA_ENTITY_ID; remove after
        // the MA player for the Sonos speaker is confirmed in local config.
        const char* body =
            "{\"template\": \"{% for s in states.media_player %}"
            "{{ s.entity_id }}:{{ s.attributes.friendly_name }};"
            "{% endfor %}\"}";
        ResponseBuffer response;
        if (!_perform(base_url, token, "/api/template", HTTP_METHOD_POST, body, &response))
        {
            return;
        }

        char entry[160];
        size_t entry_len = 0;
        for (size_t i = 0; i < response.len && entry_len < sizeof(entry) - 1; ++i)
        {
            const char c = response.data[i];
            if (c == ';')
            {
                entry[entry_len] = '\0';
                if (entry_len > 0)
                {
                    ESP_LOGI(TAG, "media_player candidate: %s", entry);
                }
                entry_len = 0;
            }
            else if (c != '\n' && c != '\r')
            {
                entry[entry_len++] = c;
            }
        }
    }

    static bool _post_json(const char* base_url, const char* token,
                           const char* path, const char* json_body)
    {
        ResponseBuffer resp_buf;
        return _perform(base_url, token, path, HTTP_METHOD_POST, json_body, &resp_buf);
    }

    bool play_music_assistant_item(const char* base_url, const char* token,
                                   const char* entity_id, const char* media_uri)
    {
        if (media_uri == nullptr || media_uri[0] == '\0')
        {
            return false;
        }

        cJSON* payload = cJSON_CreateObject();
        if (payload == nullptr)
        {
            return false;
        }
        cJSON_AddStringToObject(payload, "entity_id", entity_id);
        cJSON_AddStringToObject(payload, "media_id", media_uri);
        cJSON_AddStringToObject(payload, "media_type", "track");
        cJSON_AddStringToObject(payload, "enqueue", "play");
        char* body = cJSON_PrintUnformatted(payload);
        const bool ok = body != nullptr && _post_json(base_url, token,
                                                       "/api/services/music_assistant/play_media", body);
        if (body != nullptr)
        {
            cJSON_free(body);
        }
        cJSON_Delete(payload);
        return ok;
    }

    bool call_service(const char* base_url, const char* token,
                       const char* domain, const char* service, const char* entity_id)
    {
        char path[128];
        snprintf(path, sizeof(path), "/api/services/%s/%s", domain, service);

        char body[128];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\"}", entity_id);

        return _post_json(base_url, token, path, body);
    }

    bool set_volume(const char* base_url, const char* token,
                     const char* entity_id, float volume)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"volume_level\": %.2f}",
                 entity_id, volume);

        return _post_json(base_url, token, "/api/services/media_player/volume_set", body);
    }

    bool set_mute(const char* base_url, const char* token,
                  const char* entity_id, bool muted)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"is_volume_muted\": %s}",
                 entity_id, muted ? "true" : "false");

        return _post_json(base_url, token, "/api/services/media_player/volume_mute", body);
    }

    bool select_source(const char* base_url, const char* token,
                       const char* entity_id, const char* source)
    {
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"source\": \"%s\"}",
                 entity_id, source);

        return _post_json(base_url, token, "/api/services/media_player/select_source", body);
    }


    LightState get_light_state(const char* base_url, const char* token, const char* entity_id)
    {
        LightState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_light_state: JSON parse failed");
            return result;
        }

        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.is_on = (strcmp(state->valuestring, "on") == 0);
        }

        if (result.is_on)
        {
            cJSON* attributes = cJSON_GetObjectItem(root, "attributes");
            if (attributes != nullptr)
            {
                cJSON* brightness = cJSON_GetObjectItem(attributes, "brightness");
                if (cJSON_IsNumber(brightness))
                {
                    /* HA's light.brightness is 0-255; convert to 0-100 */
                    result.brightness_pct = (brightness->valueint * 100 + 127) / 255;
                }

                cJSON* effect = cJSON_GetObjectItem(attributes, "effect");
                if (cJSON_IsString(effect))
                {
                    result.effect = effect->valuestring;
                }

                cJSON* effect_list = cJSON_GetObjectItem(attributes, "effect_list");
                if (cJSON_IsArray(effect_list))
                {
                    int count = cJSON_GetArraySize(effect_list);
                    for (int i = 0; i < count; i++)
                    {
                        cJSON* item = cJSON_GetArrayItem(effect_list, i);
                        if (cJSON_IsString(item))
                        {
                            result.effect_list.push_back(item->valuestring);
                        }
                    }
                }
            }
        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }


    bool set_light_brightness(const char* base_url, const char* token,
                               const char* entity_id, int brightness_pct)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"brightness_pct\": %d}",
                 entity_id, brightness_pct);

        return _post_json(base_url, token, "/api/services/light/turn_on", body);
    }


    bool set_light_power(const char* base_url, const char* token,
                          const char* entity_id, bool on)
    {
        return call_service(base_url, token, "light", on ? "turn_on" : "turn_off", entity_id);
    }


    bool set_light_effect(const char* base_url, const char* token,
                           const char* entity_id, const char* effect_name)
    {
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"effect\": \"%s\"}",
                 entity_id, effect_name);

        return _post_json(base_url, token, "/api/services/light/turn_on", body);
    }


    SwitchState get_switch_state(const char* base_url, const char* token, const char* entity_id)
    {
        SwitchState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_switch_state: JSON parse failed");
            return result;
        }

        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.is_on = (strcmp(state->valuestring, "on") == 0);
        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }


    bool select_option(const char* base_url, const char* token,
                        const char* entity_id, const char* option)
    {
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"option\": \"%s\"}",
                 entity_id, option);

        return _post_json(base_url, token, "/api/services/select/select_option", body);
    }


    NumberState get_number_state(const char* base_url, const char* token, const char* entity_id)
    {
        NumberState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_number_state: JSON parse failed");
            return result;
        }

        /* For the number domain, top-level "state" IS the value, as a
           numeric string (e.g. "45.0"), not "on"/"off". */
        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.value = strtof(state->valuestring, nullptr);
        }

        cJSON* attributes = cJSON_GetObjectItem(root, "attributes");
        if (attributes != nullptr)
        {
            cJSON* min_attr = cJSON_GetObjectItem(attributes, "min");
            if (cJSON_IsNumber(min_attr))
            {
                result.min = (float)min_attr->valuedouble;
            }

            cJSON* max_attr = cJSON_GetObjectItem(attributes, "max");
            if (cJSON_IsNumber(max_attr))
            {
                result.max = (float)max_attr->valuedouble;
            }
        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }


    bool set_number_value(const char* base_url, const char* token,
                           const char* entity_id, float value)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"value\": %.2f}",
                 entity_id, value);

        return _post_json(base_url, token, "/api/services/number/set_value", body);
    }


    FanState get_fan_state(const char* base_url, const char* token, const char* entity_id)
    {
        FanState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_fan_state: JSON parse failed");
            return result;
        }

        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.is_on = (strcmp(state->valuestring, "on") == 0);
        }

        cJSON* attributes = cJSON_GetObjectItem(root, "attributes");
        if (attributes != nullptr)
        {
            cJSON* percentage = cJSON_GetObjectItem(attributes, "percentage");
            if (cJSON_IsNumber(percentage))
            {
                result.percentage = percentage->valueint;
            }

            cJSON* oscillating = cJSON_GetObjectItem(attributes, "oscillating");
            if (cJSON_IsBool(oscillating))
            {
                result.oscillating = cJSON_IsTrue(oscillating);
            }
        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }


    bool set_fan_power(const char* base_url, const char* token,
                        const char* entity_id, bool on)
    {
        return call_service(base_url, token, "fan", on ? "turn_on" : "turn_off", entity_id);
    }


    bool set_fan_percentage(const char* base_url, const char* token,
                             const char* entity_id, int percentage)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"percentage\": %d}",
                 entity_id, percentage);

        return _post_json(base_url, token, "/api/services/fan/set_percentage", body);
    }


    bool set_fan_oscillating(const char* base_url, const char* token,
                              const char* entity_id, bool oscillating)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"oscillating\": %s}",
                 entity_id, oscillating ? "true" : "false");

        return _post_json(base_url, token, "/api/services/fan/oscillate", body);
    }


    ClimateState get_climate_state(const char* base_url, const char* token, const char* entity_id)
    {
        ClimateState result;

        char path[192];
        snprintf(path, sizeof(path), "/api/states/%s", entity_id);

        ResponseBuffer resp_buf;
        if (!_perform(base_url, token, path, HTTP_METHOD_GET, nullptr, &resp_buf))
        {
            return result;
        }

        cJSON* root = cJSON_Parse(resp_buf.data);
        if (root == nullptr)
        {
            ESP_LOGE(TAG, "get_climate_state: JSON parse failed");
            return result;
        }

        cJSON* state = cJSON_GetObjectItem(root, "state");
        if (cJSON_IsString(state))
        {
            result.hvac_mode = state->valuestring;
        }

        cJSON* attributes = cJSON_GetObjectItem(root, "attributes");
        if (attributes != nullptr)
        {
            cJSON* target_temp = cJSON_GetObjectItem(attributes, "temperature");
            if (cJSON_IsNumber(target_temp))
            {
                result.target_temp = (float)target_temp->valuedouble;
            }

            cJSON* current_temp = cJSON_GetObjectItem(attributes, "current_temperature");
            if (cJSON_IsNumber(current_temp))
            {
                result.current_temp = (float)current_temp->valuedouble;
            }

            cJSON* min_temp = cJSON_GetObjectItem(attributes, "min_temp");
            if (cJSON_IsNumber(min_temp))
            {
                result.min_temp = (float)min_temp->valuedouble;
            }

            cJSON* max_temp = cJSON_GetObjectItem(attributes, "max_temp");
            if (cJSON_IsNumber(max_temp))
            {
                result.max_temp = (float)max_temp->valuedouble;
            }

            cJSON* hvac_modes = cJSON_GetObjectItem(attributes, "hvac_modes");
            if (cJSON_IsArray(hvac_modes))
            {
                int count = cJSON_GetArraySize(hvac_modes);
                for (int i = 0; i < count; i++)
                {
                    cJSON* item = cJSON_GetArrayItem(hvac_modes, i);
                    if (cJSON_IsString(item))
                    {
                        result.hvac_modes.push_back(item->valuestring);
                    }
                }
            }
        }

        cJSON_Delete(root);
        result.ok = true;
        return result;
    }


    bool set_climate_temperature(const char* base_url, const char* token,
                                  const char* entity_id, float temperature)
    {
        char body[160];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"temperature\": %.1f}",
                 entity_id, temperature);

        return _post_json(base_url, token, "/api/services/climate/set_temperature", body);
    }


    bool set_climate_hvac_mode(const char* base_url, const char* token,
                                const char* entity_id, const char* hvac_mode)
    {
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\": \"%s\", \"hvac_mode\": \"%s\"}",
                 entity_id, hvac_mode);

        return _post_json(base_url, token, "/api/services/climate/set_hvac_mode", body);
    }
}
