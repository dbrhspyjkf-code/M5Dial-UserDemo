/**
 * @file lyrics.cpp
 */
#include "lyrics.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace LYRICS
{
    namespace
    {
        const char* TAG = "lyrics";

        /* Storage is link-time, not heap: inside the player the runtime heap
           fragments down to a few KB of largest free block (see
           album_art_stream) and CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS=y
           turns any failed allocation into a reboot - the same rationale as
           the album-art staging buffer. Sized for typical LRC files
           (~2-6 KB of text); anything longer keeps its first lines. */
        constexpr int MAX_LINES = 220;
        constexpr size_t ARENA_BYTES = 12 * 1024;
        constexpr size_t MAX_LINE_BYTES = 240;
        /* The proxy is our own radio_relay, whose /lyrics body is
           {"ok":...,"synced":"...","plain":...} in that order, HTTP/1.0 with
           a fixed Content-Length. The body is therefore never buffered: a
           streamed scan waits for the literal "synced" key and unescapes its
           string value straight into the LRC parser - no JSON tree, no body
           copy (a 96 KB std::string growth is exactly what this heap cannot
           survive). */
        constexpr char TARGET_KEY[] = "\"synced\"";
        constexpr int TARGET_KEY_LEN = 8;
        /* The proxy walks four LRCLIB stages for an uncached track and can
           take seconds; its 6 h result cache makes every later fetch fast. */
        constexpr uint32_t HTTP_TIMEOUT_MS = 8000;
        /* While the player is open this heap shows ~23 KB total free but a
           largest block under 6 KB (2026-10-31 log: a 4 KB xTaskCreate
           stack never fit, every fetch was gated out). The task stack and
           TCB are therefore link-time, like the lyrics arena itself: the
           fetch path is left with only small allocations (~1.5 KB HTTP
           client, pbufs, strings). Raw malloc failures return NULL here
           (stock_client precedent) and are logged + backed off. */
        constexpr size_t MIN_FREE_HEAP = 6 * 1024;
        constexpr int64_t RETRY_BACKOFF_MS = 15000;
        constexpr int64_t RETRY_GIVEUP_MS = 120000;
        /* Heals the tiny race where a request lands between the fetch task's
           final want-check and its flag clear: without it that track would
           sit on LOADING until the next one. */
        constexpr int64_t STALE_FETCH_MS = 30000;
        constexpr int64_t STAND_DOWN_WAIT_MS = 200;
        /* Plain-HTTP esp_http_client needs ~2-3 KB of call stack. */
        constexpr uint32_t TASK_STACK = 4096;

        /* Fetch task's stack + TCB: static, like the arena. Spawning a task
           from the fragmented heap inside the player used to be the one
           allocation that could not be made at any gate threshold. */
        StackType_t s_task_stack[TASK_STACK];
        StaticTask_t s_task_tcb;
        /* Core 0 has no free RSA interrupt slots once ir_bridge takes its
           RMT channels at boot (see album_art_stream). */
        constexpr BaseType_t TASK_CORE = 1;
        constexpr UBaseType_t TASK_PRIORITY = 5;

        SemaphoreHandle_t s_mutex = nullptr;
        std::string s_url;

        /* Published lines (mutex): times + arena offsets of NUL-terminated
           UTF-8 line texts. s_arena/s_sort are written by the single fetch
           task between requests; the UI thread only reads them when its own
           cached state is READY, which request() flips away synchronously. */
        char s_arena[ARENA_BYTES];
        float s_line_time[MAX_LINES];
        uint16_t s_line_off[MAX_LINES];
        int s_line_count = 0;

        /* Parse scratch (fetch task only). Multi-timestamp lines (chorus
           repeats) expand out of order, hence the sort pass. */
        struct SortItem
        {
            float time;
            uint16_t offset;
        };
        SortItem s_sort[MAX_LINES];
        int s_sort_count = 0;

        State s_state = State::IDLE;
        std::string s_key;
        std::string s_want_title;
        std::string s_want_artist;
        int s_want_duration = 0;
        bool s_in_flight = false;
        std::atomic<uint32_t> s_generation{0};
        int64_t s_requested_ms = 0;
        int64_t s_retry_after_ms = 0;
        int s_fail_streak = 0;

        int64_t now_ms() { return esp_timer_get_time() / 1000; }
        void lock() { xSemaphoreTake(s_mutex, portMAX_DELAY); }
        void unlock() { xSemaphoreGive(s_mutex); }

        /* Query params carry Chinese titles/artists: percent-encode anything
           outside the RFC 3986 unreserved set. */
        std::string url_encode(const std::string& value)
        {
            static const char* hex = "0123456789ABCDEF";
            std::string out;
            out.reserve(value.size() * 3);
            for (const unsigned char c : value)
            {
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                    c == '.' || c == '~')
                {
                    out += static_cast<char>(c);
                }
                else
                {
                    out += '%';
                    out += hex[c >> 4];
                    out += hex[c & 0xF];
                }
            }
            return out;
        }

        void append_line(const float time, const std::string& text, size_t& cursor)
        {
            if (s_sort_count >= MAX_LINES || cursor + text.size() + 1 > ARENA_BYTES)
            {
                return;
            }
            const uint16_t offset = static_cast<uint16_t>(cursor);
            memcpy(s_arena + cursor, text.data(), text.size());
            cursor += text.size() + 1;
            s_sort[s_sort_count].time = time;
            s_sort[s_sort_count].offset = offset;
            ++s_sort_count;
        }

        void parse_lrc_line(const std::string& raw, float& offset_seconds, size_t& cursor)
        {
            std::string text = raw;
            while (!text.empty() && (text.back() == '\r' || text.back() == ' '))
            {
                text.pop_back();
            }
            size_t p = 0;
            float first_time = -1.0f;
            float extra_time[7];
            int extra_count = 0;
            while (p + 1 < text.size() && text[p] == '[')
            {
                const size_t close = text.find(']', p);
                if (close == std::string::npos)
                {
                    break;
                }
                /* [offset:+ms] shifts every timestamp (positive = earlier). */
                if (text.compare(p + 1, 7, "offset:") == 0)
                {
                    const float ms = strtof(text.c_str() + p + 8, nullptr);
                    if (ms != 0.0f)
                    {
                        offset_seconds = ms / 1000.0f;
                    }
                    p = close + 1;
                    continue;
                }
                int minutes = 0;
                int seconds = 0;
                float fraction = 0.0f;
                if (sscanf(text.c_str() + p + 1, "%d:%d%f", &minutes, &seconds,
                           &fraction) < 2)
                {
                    break;   /* [ti:/[ar:/[al:] metadata - keep as text? no: drop */
                }
                const float t = minutes * 60.0f + seconds +
                                ((fraction > 0.0f && fraction < 1.0f) ? fraction : 0.0f);
                if (first_time < 0.0f)
                {
                    first_time = t;
                }
                else if (extra_count < 7)
                {
                    extra_time[extra_count++] = t;
                }
                p = close + 1;
            }
            if (first_time < 0.0f)
            {
                return;   /* metadata tag lines and blank separators */
            }
            if (p < text.size())
            {
                text.erase(0, p);
            }
            else
            {
                text.clear();
            }
            if (text.size() > MAX_LINE_BYTES)
            {
                size_t cut = MAX_LINE_BYTES;
                while (cut > 0 && cut < text.size() &&
                       (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
                {
                    --cut;
                }
                text.resize(cut);
            }
            append_line(first_time - offset_seconds, text, cursor);
            for (int i = 0; i < extra_count; ++i)
            {
                append_line(extra_time[i] - offset_seconds, text, cursor);
            }
        }

        int hex_value(const char c)
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }

        /* Streamed JSON scan of the proxy reply: wait for "synced", then
           unescape its string value, splitting the LRC into lines on the fly. */
        struct BodyScan
        {
            enum class Phase { SEEK_KEY, AFTER_KEY, IN_STRING, ESCAPE, UNI4, DONE };

            Phase phase = Phase::SEEK_KEY;
            int key_phase = 0;
            int after = 0;          /* AFTER_KEY: 0 before ':', 1 after it */
            int uni_count = 0;
            unsigned uni_acc = 0;
            unsigned pending_high = 0;   /* leading UTF-16 surrogate */
            bool good = false;      /* synced string closed cleanly (or null) */
            std::string line;
            float offset_seconds = 0.0f;
            size_t cursor = 0;      /* s_arena write position */

            BodyScan() { s_sort_count = 0; }

            bool finished() const { return phase == Phase::DONE; }

            void append(const char c)
            {
                if (line.size() < MAX_LINE_BYTES)
                {
                    line += c;
                }
            }

            void append_codepoint(unsigned cp)
            {
                /* Combine UTF-16 surrogate pairs (emoji in lyrics). */
                if (cp >= 0xD800 && cp <= 0xDBFF)
                {
                    pending_high = cp;
                    return;
                }
                if (pending_high != 0)
                {
                    const unsigned high = pending_high;
                    pending_high = 0;
                    if (cp >= 0xDC00 && cp <= 0xDFFF)
                    {
                        emit(0x10000 + ((high - 0xD800) << 10) + (cp - 0xDC00));
                    }
                    else
                    {
                        emit(0xFFFD);
                        emit(cp);
                    }
                    return;
                }
                emit(cp);
            }

            void emit(unsigned cp)
            {
                char encoded[4];
                int length = 0;
                if (cp < 0x80)
                {
                    encoded[length++] = static_cast<char>(cp);
                }
                else if (cp < 0x800)
                {
                    encoded[length++] = static_cast<char>(0xC0 | (cp >> 6));
                    encoded[length++] = static_cast<char>(0x80 | (cp & 0x3F));
                }
                else if (cp <= 0xFFFF)
                {
                    encoded[length++] = static_cast<char>(0xE0 | (cp >> 12));
                    encoded[length++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    encoded[length++] = static_cast<char>(0x80 | (cp & 0x3F));
                }
                else
                {
                    encoded[length++] = static_cast<char>(0xF0 | (cp >> 18));
                    encoded[length++] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                    encoded[length++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    encoded[length++] = static_cast<char>(0x80 | (cp & 0x3F));
                }
                for (int i = 0; i < length; ++i)
                {
                    append(encoded[i]);
                }
            }

            void flush_line()
            {
                if (!line.empty())
                {
                    parse_lrc_line(line, offset_seconds, cursor);
                }
                line.clear();
            }

            /* Returns false on a malformed body (aborts the whole fetch). */
            bool feed(const char c)
            {
                switch (phase)
                {
                    case Phase::SEEK_KEY:
                        if (c == TARGET_KEY[key_phase])
                        {
                            if (++key_phase == TARGET_KEY_LEN)
                            {
                                phase = Phase::AFTER_KEY;
                                after = 0;
                            }
                        }
                        else
                        {
                            key_phase = c == TARGET_KEY[0] ? 1 : 0;
                        }
                        return true;

                    case Phase::AFTER_KEY:
                        if (after == 0)
                        {
                            if (c == ':')
                            {
                                after = 1;
                            }
                            else if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                            {
                                phase = Phase::DONE;
                                return false;
                            }
                            return true;
                        }
                        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                        {
                            return true;
                        }
                        if (c == '"')
                        {
                            line.clear();
                            phase = Phase::IN_STRING;
                            return true;
                        }
                        if (c == 'n')
                        {
                            good = true;   /* null: no synced lyrics */
                            phase = Phase::DONE;
                            return true;
                        }
                        phase = Phase::DONE;
                        return false;

                    case Phase::IN_STRING:
                        if (c == '"')
                        {
                            flush_line();
                            good = true;
                            phase = Phase::DONE;
                            return true;
                        }
                        if (c == '\\')
                        {
                            phase = Phase::ESCAPE;
                            return true;
                        }
                        if (c == '\n')
                        {
                            flush_line();
                            return true;
                        }
                        if (c != '\r')
                        {
                            append(c);
                        }
                        return true;

                    case Phase::ESCAPE:
                        phase = Phase::IN_STRING;
                        switch (c)
                        {
                            case 'n':  append('\n'); return true;
                            case 't':  append('\t'); return true;
                            case 'r':  append('\r'); return true;
                            case 'b':  append('\b'); return true;
                            case 'f':  append('\f'); return true;
                            case '"':  append('"'); return true;
                            case '\\': append('\\'); return true;
                            case '/':  append('/'); return true;
                            case 'u':
                                phase = Phase::UNI4;
                                uni_count = 0;
                                uni_acc = 0;
                                return true;
                            default:
                                phase = Phase::DONE;
                                return false;
                        }

                    case Phase::UNI4:
                    {
                        const int digit = hex_value(c);
                        if (digit < 0)
                        {
                            phase = Phase::DONE;
                            return false;
                        }
                        uni_acc = (uni_acc << 4) | static_cast<unsigned>(digit);
                        if (++uni_count < 4)
                        {
                            return true;
                        }
                        phase = Phase::IN_STRING;
                        append_codepoint(uni_acc);
                        return true;
                    }

                    case Phase::DONE:
                        return true;   /* ignore the rest ("plain" etc.) */
                }
                return true;
            }
        };

        bool http_get_streamed(const std::string& url, const uint32_t generation,
                               BodyScan& scan, int& status_out, int& bytes_out)
        {
            esp_http_client_config_t config = {};
            config.url = url.c_str();
            config.timeout_ms = HTTP_TIMEOUT_MS;
            /* 512 like the ai-passport player: its heap fragments to ~5 KB
               blocks while playing and lyrics still fetch; every byte of RX
               buffer is a contiguous allocation this device may not have. */
            config.buffer_size = 512;
            config.buffer_size_tx = 256;
            esp_http_client_handle_t client = esp_http_client_init(&config);
            if (client == nullptr)
            {
                ESP_LOGW(TAG, "http client init failed");
                return false;
            }

            bool ok = false;
            if (esp_http_client_open(client, 0) == ESP_OK)
            {
                esp_http_client_fetch_headers(client);
                status_out = esp_http_client_get_status_code(client);
                if (status_out == 200)
                {
                    char chunk[512];
                    bool broken = false;
                    int received = 0;
                    while ((received = esp_http_client_read(
                                client, chunk, sizeof(chunk))) > 0)
                    {
                        bytes_out += received;
                        for (int i = 0; i < received; ++i)
                        {
                            if (!scan.feed(chunk[i]))
                            {
                                broken = true;
                                break;
                            }
                        }
                        if (broken || scan.finished())
                        {
                            break;
                        }
                        /* The request was superseded (reset/newer track):
                           drop it now instead of holding the buffers. */
                        if (s_generation.load() != generation)
                        {
                            broken = true;
                            break;
                        }
                    }
                    ok = !broken && scan.finished() && scan.good;
                }
            }
            else
            {
                ESP_LOGW(TAG, "http open failed");
            }
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            return ok;
        }

        /* Sort by time, publish into the visible arrays. Caller holds the mutex. */
        void publish_scan()
        {
            std::sort(s_sort, s_sort + s_sort_count,
                      [](const SortItem& a, const SortItem& b) { return a.time < b.time; });
            s_line_count = std::min(s_sort_count, MAX_LINES);
            for (int i = 0; i < s_line_count; ++i)
            {
                s_line_time[i] = s_sort[i].time;
                s_line_off[i] = s_sort[i].offset;
            }
            if (s_line_count > 0)
            {
                s_state = State::READY;
                s_fail_streak = 0;
            }
            else
            {
                /* Synced was null or the file had no timed lines: the proxy
                   caches its (negative) result, so back off instead of
                   re-asking every poll. */
                s_state = State::NONE;
                ++s_fail_streak;
                s_retry_after_ms = now_ms() + (s_fail_streak > 1 ? RETRY_GIVEUP_MS
                                                                 : RETRY_BACKOFF_MS);
                ESP_LOGI(TAG, "no synced lyrics (streak %d)", s_fail_streak);
            }
        }

        void fetch_task(void*)
        {
            std::string title;
            std::string artist;
            int duration = 0;
            uint32_t generation = 0;
            bool have_want = false;
            lock();
            if (!s_want_title.empty())
            {
                title = s_want_title;
                artist = s_want_artist;
                duration = s_want_duration;
                generation = s_generation.load();
                have_want = true;
            }
            unlock();

            /* A request that lands mid-fetch rewrites the want keys; the next
               round picks them up, so rapid track skips never leave the old
               lyrics behind (4 rounds cover every realistic skip burst). */
            for (int round = 0; have_want && round < 4; ++round)
            {
                std::string url = s_url + "?title=" + url_encode(title) +
                                  "&artist=" + url_encode(artist);
                if (duration > 0)
                {
                    url += "&duration=" + std::to_string(duration);
                }

                BodyScan scan;
                int http_status = 0;
                int http_bytes = 0;
                if (http_get_streamed(url, generation, scan, http_status, http_bytes))
                {
                    lock();
                    if (!s_want_title.empty() && s_want_title == title &&
                        s_want_artist == artist && s_generation.load() == generation)
                    {
                        publish_scan();
                        ESP_LOGI(TAG, "published %d lines '%.32s'",
                                 s_line_count, title.c_str());
                        have_want = false;
                    }
                    else
                    {
                        ESP_LOGI(TAG, "fetch superseded '%.32s'", title.c_str());
                    }
                    unlock();
                }
                else
                {
                    lock();
                    if (!s_want_title.empty() && s_want_title == title &&
                        s_want_artist == artist && s_generation.load() == generation)
                    {
                        s_state = State::NONE;
                        ++s_fail_streak;
                        s_retry_after_ms = now_ms() + RETRY_BACKOFF_MS;
                        have_want = false;
                    }
                    unlock();
                    ESP_LOGW(TAG, "http failed status=%d bytes=%d '%.32s'",
                             http_status, http_bytes, title.c_str());
                }
                if (!have_want)
                {
                    break;
                }
                lock();
                if (s_want_title.empty())
                {
                    unlock();
                    break;
                }
                title = s_want_title;
                artist = s_want_artist;
                duration = s_want_duration;
                generation = s_generation.load();
                unlock();
            }

            lock();
            s_in_flight = false;
            unlock();
            vTaskDelete(nullptr);
        }
    }

    void configure(const char* lyrics_url)
    {
        if (s_mutex == nullptr)
        {
            s_mutex = xSemaphoreCreateMutex();
        }
        if (s_mutex == nullptr)
        {
            return;
        }
        lock();
        s_url = lyrics_url != nullptr ? lyrics_url : "";
        unlock();
    }

    void request(const std::string& title, const std::string& artist,
                 const int duration_seconds)
    {
        if (s_mutex == nullptr || s_url.empty() || title.empty())
        {
            return;
        }

        bool spawn = false;
        lock();
        const std::string key = artist + "|" + title;
        const int64_t now = now_ms();
        bool refetch = true;
        if (key == s_key)
        {
            if (s_state == State::READY)
            {
                refetch = false;
            }
            else if (s_state == State::FETCHING)
            {
                refetch = (now - s_requested_ms) > STALE_FETCH_MS && !s_in_flight;
            }
            else   /* NONE: backoff window, then retry (proxy may have it now) */
            {
                refetch = now >= s_retry_after_ms;
            }
        }
        else
        {
            s_fail_streak = 0;
        }
        if (!refetch)
        {
            unlock();
            return;
        }

        s_key = key;
        s_want_title = title;
        s_want_artist = artist;
        s_want_duration = duration_seconds;
        s_requested_ms = now;
        s_state = State::FETCHING;
        ESP_LOGI(TAG, "request '%.32s | %.32s' dur=%ds", title.c_str(),
                 artist.c_str(), duration_seconds);
        if (!s_in_flight)
        {
            /* With stack/TCB/arena all static, the fetch's largest single
               allocation is the ~512-byte HTTP RX buffer; this gate only
               refuses when even small allocations would thrash. */
            if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < MIN_FREE_HEAP)
            {
                s_state = State::NONE;
                s_retry_after_ms = now + RETRY_BACKOFF_MS;
                unlock();
                ESP_LOGW(TAG, "low heap, lyrics skipped");
                return;
            }
            s_in_flight = true;
            spawn = true;
        }
        unlock();

        if (!spawn)
        {
            return;   /* the in-flight task picks up the new want */
        }
        if (xTaskCreateStatic(fetch_task, "sonos_lyrics", TASK_STACK, nullptr,
                              TASK_PRIORITY, s_task_stack, &s_task_tcb) == nullptr)
        {
            lock();
            s_in_flight = false;
            s_state = State::NONE;
            s_retry_after_ms = now_ms() + RETRY_BACKOFF_MS;
            unlock();
            ESP_LOGW(TAG, "could not spawn lyrics task");
        }
    }

    void reset()
    {
        if (s_mutex == nullptr)
        {
            return;
        }
        lock();
        s_generation++;
        s_key.clear();
        s_want_title.clear();
        s_want_artist.clear();
        s_want_duration = 0;
        s_state = State::IDLE;
        s_line_count = 0;
        s_fail_streak = 0;
        unlock();
        /* Give an in-flight fetch a moment to notice the generation bump (it
           checks between chunks), mirroring the led_matrix stand-down: the
           launcher's app-exit leak check should not catch the fetch's
           transient buffers. Never waits out a stuck connect. */
        const int64_t deadline = now_ms() + STAND_DOWN_WAIT_MS;
        while (now_ms() < deadline)
        {
            lock();
            const bool busy = s_in_flight;
            unlock();
            if (!busy)
            {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    State state()
    {
        if (s_mutex == nullptr)
        {
            return State::IDLE;
        }
        lock();
        const State value = s_state;
        unlock();
        return value;
    }

    int index_for_position(const float position_seconds)
    {
        if (s_mutex == nullptr)
        {
            return -1;
        }
        lock();
        int index = -1;
        if (s_line_count > 0 && position_seconds >= s_line_time[0])
        {
            index = 0;
            while (index + 1 < s_line_count && s_line_time[index + 1] <= position_seconds)
            {
                ++index;
            }
        }
        unlock();
        return index;
    }

    void line(const int index, std::string& out)
    {
        out.clear();
        if (s_mutex == nullptr || index < 0)
        {
            return;
        }
        lock();
        if (index < s_line_count)
        {
            out.assign(s_arena + s_line_off[index]);
        }
        unlock();
    }
}
