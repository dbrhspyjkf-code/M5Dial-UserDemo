/**
 * @file app_sonos.cpp
 */
#include "app_sonos.h"
#include "../common_define.h"
#include "../utilities/album_art_stream/album_art_stream.h"
#include "../utilities/ha_client/ha_client.h"
#include "../utilities/wifi_connect_wrap/wifi_connect_wrap.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include "esp_log.h"
#include "esp_heap_caps.h"

using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::SONOS;

namespace
{
    constexpr uint32_t POLL_MS = 2000;
    /* WiFi 自愈 (2026-11-12 实测故障): 关联和 RSSI 都正常但 mDNS 解析
       挂死, HA 调用全部秒败, 应用卡在 OFFLINE 屏, 只有重启能救。连续
       失败达 WIFI_REHEAL_AFTER_FAILS 次 (约 20-40s) 且过了冷却就强制
       重新关联 (重建 DHCP/multicast, 修复 .local 解析); HA 真宕机时
       重连无害, 按冷却节律重复。404 (实体消失) 不触发 - 重连救不了。 */
    constexpr uint32_t WIFI_REHEAL_AFTER_FAILS = 8;
    constexpr uint32_t WIFI_REHEAL_COOLDOWN_MS = 60000;
    constexpr uint32_t PROGRESS_REFRESH_MS = 500;
    constexpr uint32_t MARQUEE_REFRESH_MS = 250;
    constexpr uint32_t VOLUME_DEBOUNCE_MS = 400;
    constexpr uint32_t VOLUME_DISPLAY_MS = 1200;
    constexpr uint32_t CONTROLS_DISPLAY_MS = 3000;
    constexpr float VOLUME_STEP = 0.05f;
    constexpr int SWIPE_DISTANCE = 50;
    // Tap band of the status screen's "<" glyph (GUI_Base::_draw_quit_button
    // draws it at y=215): tapping there leaves the app, the rest retries.
    constexpr int STATUS_EXIT_TOP_Y = 190;
    // A single button press may turn out to be the first half of a double
    // click, so the app waits this long after release before quitting.
    constexpr uint32_t DOUBLE_CLICK_MS = 350;
    // Covers: give up quickly on a bad link so the dial stays responsive.
    constexpr uint32_t ART_RETRY_BACKOFF_MS = 5000;
    constexpr int ART_MAX_FAILURES_PER_TRACK = 3;
    // Every attempt opens a new TCP connection, and a closed connection sits
    // in TIME_WAIT; retrying in 400 ms churned the 10-socket pool empty, after
    // which cover AND queue requests failed with "sock < 0" for minutes.
    // One attempt per poll (2 s) at most.
    constexpr uint32_t ART_RETRY_NEXT_SOURCE_MS = 2500;
    constexpr size_t ART_MIN_FREE_HEAP = 16 * 1024;
    constexpr int QUEUE_PREVIEW_ROWS = 2;
    constexpr uint8_t ALBUM_ART_DARKEN_ALPHA = 70;
    /* Dial page order. Each page is one speaker; both live on the same HA
       instance, so only the entity ids and the queue capability differ.
       Both pages browse the Music Assistant queue of their own speaker;
       queue_source is only for taking a speaker back from an external
       input (the Arc's HDMI/TV), which the HomePod has no equivalent
       of. */
    constexpr SONOS::PageCfg PAGE_CFGS[SONOS::PAGE_COUNT] = {
        {
            "SONOS", SONOS_HA_BASE_URL, SONOS_HA_TOKEN, SONOS_ENTITY_ID,
#if defined(SONOS_MA_ENTITY_ID)
            SONOS_MA_ENTITY_ID,
#else
            "",
#endif
            true,
            "Music Assistant Queue"
        },
        {
            "HOMEPOD", SONOS_HA_BASE_URL, SONOS_HA_TOKEN, SONOS_POD_ENTITY_ID,
#if defined(SONOS_POD_ALT_ENTITY_ID)
            SONOS_POD_ALT_ENTITY_ID,
#else
            "",
#endif
            // 2026-11-12: MA nightly delivers real audio to the HomePod again
            // (Sendspin/AirPlay2 bridge), so the pod's MA queue is live and
            // browsable; qi_ju_shi_2 remains the source for external casts.
            // (10-22 had this false: the RAOP/AirPlay1 era queue was silent.)
            true,
            ""
        },
    };
#if defined(SONOS_MA_API_URL) && defined(SONOS_MA_API_TOKEN)
    constexpr const char* MA_API_URL = SONOS_MA_API_URL;
    constexpr const char* MA_TOKEN = SONOS_MA_API_TOKEN;
    constexpr bool MA_API_READY = true;
#else
    constexpr const char* MA_API_URL = "";
    constexpr const char* MA_TOKEN = "";
    constexpr bool MA_API_READY = false;
#endif
#if defined(SONOS_LYRICS_URL)
    constexpr const char* LYRICS_URL = SONOS_LYRICS_URL;
    constexpr bool LYRICS_READY = true;
#else
    constexpr const char* LYRICS_URL = "";
    constexpr bool LYRICS_READY = false;
#endif
    /* Tapping the title/artist rows toggles the lyrics view. The band sits
       between the playback-button band (y 98..142) and the status region
       (y 202+). */
    constexpr int LYRICS_BAND_TOP = 143;
    constexpr int LYRICS_BAND_BOTTOM = 201;
    /* Lyrics line lookups are cheap; 500 ms matches the progress cadence. */
    constexpr uint32_t LYRICS_CHECK_MS = 500;
    static const char* ART_TAG = "sonos_art";

    /* States where HA/MA is really reporting playback. Anything else
       (idle/off) still means "reachable, just nothing playing" and must not
       be mistaken for a connection failure. */
    bool is_playback_state(const std::string& state, bool ok)
    {
        return ok && (state == "playing" || state == "paused" || state == "buffering");
    }

    /* Carried over from the retired HomePod app: "AirPlay via Home Assistant"
       is a transport description, not a performer, and MA may leave the track
       artist empty while the album artist is known. */
    bool is_airplay_source_label(const std::string& value)
    {
        return value == "AirPlay via Home Assistant";
    }

    std::string performer_from(const HA_CLIENT::MediaPlayerState& media)
    {
        if (!media.artist.empty() && !is_airplay_source_label(media.artist))
        {
            return media.artist;
        }
        if (!media.album_artist.empty() && !is_airplay_source_label(media.album_artist))
        {
            return media.album_artist;
        }
        return {};
    }

    bool is_offline_state(const std::string& state)
    {
        return state == "unavailable" || state == "unknown";
    }

    std::string make_art_key(const SONOS::Data_t& data)
    {
        // Artwork URLs may contain rotating cache tokens; a new title is the
        // reliable track boundary and prevents repeated cover downloads.
        return data.title.empty() ? "(no-title)" : data.title;
    }

    int64_t days_from_civil(int year, unsigned month, unsigned day)
    {
        year -= month <= 2;
        const int era = (year >= 0 ? year : year - 399) / 400;
        const unsigned year_of_era = static_cast<unsigned>(year - era * 400);
        const unsigned day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
        const unsigned day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
        return era * 146097 + static_cast<int>(day_of_era) - 719468;
    }

    bool parse_ha_utc_timestamp(const std::string& value, time_t* timestamp)
    {
        int year, month, day, hour, minute, second;
        if (value.size() < 19 ||
            sscanf(value.c_str(), "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour, &minute, &second) != 6 ||
            month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
            minute < 0 || minute > 59 || second < 0 || second > 60)
        {
            return false;
        }

        int64_t seconds = days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 86400LL +
                          hour * 3600 + minute * 60 + second;
        const char* timezone = value.c_str() + 19;
        if (*timezone == '+' || *timezone == '-')
        {
            int timezone_hour = 0;
            int timezone_minute = 0;
            if (sscanf(timezone + 1, "%d:%d", &timezone_hour, &timezone_minute) == 2 &&
                timezone_hour <= 23 && timezone_minute <= 59)
            {
                const int offset = timezone_hour * 3600 + timezone_minute * 60;
                seconds += *timezone == '+' ? -offset : offset;
            }
        }
        *timestamp = static_cast<time_t>(seconds);
        return true;
    }
}

void AppSonos::onSetup()
{
    setAppName("AppSonos");
    setAllowBgRunning(false);
    // Reset field-by-field. Data_t embeds the ~5.6 KB queue snapshot; a
    // braced temporary of the whole struct overflows the 8 KB main task
    // stack (verified: entering Sonos restarted the device).
    LYRICS::configure(LYRICS_URL);
    _data.hal = static_cast<HAL::HAL*>(getUserData());
    _data.state = State::CONNECTING;
    _data.view = View::NOW_PLAYING;
    // 2026-11-12: HOMEPOD opens first by default - play_music 的高频出口
    // (起居室 HomePod)在这页; 客厅 Sonos 多日不开机, 翻页双击随时可到。
    _data.page = SONOS::Page::HOMEPOD;
    _data.alt_source_active = false;
    _data.error_message.clear();
    _data.queue_message.clear();
    _data.media_state.clear();
    _data.title.clear();
    _data.artist.clear();
    _data.entity_picture.clear();
    _data.art_key.clear();
    _data.media_position_updated_at.clear();
    _data.queue.clear();
    _data.queue_selected_index = 0;
    _data.last_queue_render_ms = 0;
    _data.media_position = 0.0f;
    _data.media_duration = 0.0f;
    _data.volume = 0.5f;
    _data.position_received_ms = 0;
    _data.last_progress_render_ms = 0;
    _data.last_marquee_render_ms = 0;
    _data.marquee_offset_px = 0;
    _data.last_poll_ms = 0;
    _data.volume_display_until_ms = 0;
    _data.controls_visible_until_ms = 0;
    _data.has_album_art = false;
    _data.controls_visible = false;
    _data.poll_fail_count = 0;
    _data.volume_dirty = false;
    _data.muted = false;
    _data.volume_up_intent = false;
    _data.external_input = false;
    _data.last_volume_change_ms = 0;
    _data.lyrics_index = -1;
    _data.lyrics_state = LYRICS::State::IDLE;
    _data.last_lyrics_check_ms = 0;
}

const SONOS::PageCfg& AppSonos::_page() const
{
    return PAGE_CFGS[static_cast<int>(_data.page)];
}

void AppSonos::_switch_page(int direction)
{
    const int next = static_cast<int>(_data.page) + direction;
    if (next < 0 || next >= PAGE_COUNT)
    {
        // Clamped carousel: turning past either end does nothing, so a dial
        // that gets nudged twice cannot bounce back and forth.
        return;
    }

    // A volume change still inside its debounce window belongs to the
    // speaker we are leaving - flush it before the page (and entity) changes.
    if (_data.volume_dirty)
    {
        _push_volume();
    }

    _data.page = static_cast<Page>(next);
    _data.state = State::CONNECTING;
    _data.view = View::NOW_PLAYING;
    _data.error_message.clear();
    _data.queue_message.clear();
    _data.queue.clear();
    _data.poll_fail_count = 0;
    _data.volume_dirty = false;
    _data.muted = false;
    _data.volume_up_intent = false;
    _data.external_input = false;
    _data.alt_source_active = false;
    _data.media_state.clear();
    _data.title.clear();
    _data.artist.clear();
    _data.entity_picture.clear();
    _data.entity_picture_local.clear();
    _data.lyrics_index = -1;
    _data.lyrics_state = LYRICS::State::IDLE;
    _data.last_lyrics_check_ms = 0;
    _data.media_position = 0.0f;
    _data.media_duration = 0.0f;
    _data.media_position_updated_at.clear();
    _data.position_received_ms = 0;
    _data.art_key.clear();
    _data.has_album_art = false;
    _data.art_fail_count = 0;
    _data.art_stage = 0;
    _data.art_retry_after_ms = 0;
    _data.marquee_offset_px = 0;
    _data.last_marquee_render_ms = millis();
    _data.last_progress_render_ms = 0;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.volume_display_until_ms = 0;
    _gui.resetQueueScroll(0);
    _gui.setTabs(PAGE_CFGS[0].label, PAGE_CFGS[1].label, next);

    // The new page needs a fresh state read: its speaker may be playing,
    // idle, or the configured entity may not exist at all.
    _render();
    _refresh_state();
    if (_data.state == State::ERROR)
    {
        _render();
        return;
    }
    _data.state = State::POLLING;
    _data.last_poll_ms = millis();
    _render();
    if (_refresh_album_art_snapshot())
    {
        _render();
    }
}

void AppSonos::_refresh_state()
{
    const std::string previous_title = _data.title;
    const std::string previous_artist = _data.artist;
    const PageCfg& cfg = _page();
    HA_CLIENT::MediaPlayerState media = HA_CLIENT::get_state(
        cfg.base_url, cfg.token, cfg.entity_id);

    // A page may have a second entity for the same speaker (native Sonos vs
    // Music Assistant, or MA vs a direct AirPlay target). Follow whichever
    // entity is actually playing; the primary keeps priority when healthy.
    //
    // 2026-11-12 (HomePod): primary qi_ju_shi_2 sees external AirPlay casts,
    // alt qi_ju_shi sees MA playback. A held-but-paused external session
    // must NOT mask an actually playing MA queue, so a *playing* alt wins
    // over a merely paused primary; otherwise primary keeps priority.
    //
    // Idle is a normal state, not a failure: with nothing playing the entity
    // keeps reporting the last track and "idle". Accepting only
    // playing/paused used to leave media.ok false, which the app reported as
    // "HOME ASSISTANT OFFLINE" after three polls and then refused to leave.
    _data.alt_source_active = false;
    if (cfg.alt_entity_id[0] != '\0' && media.state != "playing")
    {
        const HA_CLIENT::MediaPlayerState alt_state = HA_CLIENT::get_state(
            cfg.base_url, cfg.token, cfg.alt_entity_id);
        const bool alt_playback = is_playback_state(alt_state.state, alt_state.ok);
        if ((alt_state.state == "playing") ||
            (!is_playback_state(media.state, media.ok) && alt_playback) ||
            (!media.ok && alt_state.ok))
        {
            media = alt_state;
            _data.alt_source_active = true;
        }
    }
    if (!media.ok)
    {
        ++_data.poll_fail_count;
        if (_data.poll_fail_count >= 3)
        {
            _data.state = State::ERROR;
            // 404 means the configured entity no longer exists in HA (renamed
            // or integration removed) - a completely different problem from an
            // unreachable server, and it never fixes itself by retrying.
            _data.error_message = media.http_status == 404
                ? "ENTITY NOT FOUND" : "HOME ASSISTANT OFFLINE";
        }
        // WiFi 自愈: 连续失败达阈值且冷却已过 → 强制重新关联 (见文件头
        // WIFI_REHEAL 注释)。跳过 404 - 实体消失不是网络问题, 重连无用。
        if (media.http_status != 404 &&
            _data.poll_fail_count >= WIFI_REHEAL_AFTER_FAILS &&
            millis() - _data.last_wifi_heal_ms > WIFI_REHEAL_COOLDOWN_MS)
        {
            _data.last_wifi_heal_ms = millis();
            ESP_LOGW(_tag, "%u consecutive HA failures (http %d) - forcing WiFi reassociate",
                     (unsigned)_data.poll_fail_count, media.http_status);
            WIFI_CONNECT::reconnect(4000);
        }
        return;
    }

    _data.poll_fail_count = 0;

    // The speaker itself is gone (powered off / dropped off the network).
    // Keep polling so the player view comes back on its own once it returns.
    if (is_offline_state(media.state))
    {
        _data.state = State::ERROR;
        _data.error_message = "SPEAKER OFFLINE";
        return;
    }
    if (_data.title != media.title)
    {
        _data.marquee_offset_px = 0;
        _data.last_marquee_render_ms = millis();
    }
    _data.media_state = media.state;
    _data.title = media.title;
    _data.artist = performer_from(media);
    // Where to load the cover from:
    //  - A CDN we can rewrite (Apple mzstatic / QQ) is best: album_art_stream
    //    turns it into a ~9-14 KB 150x150 JPEG over plain HTTP, so there is
    //    no TLS handshake (which kept failing with status -1 here) and no
    //    200 KB download.
    //  - Anything else (HA-hosted art, unknown CDNs) goes through HA's own
    //    media proxy: plain HTTP on the LAN, and LGFX decimates the original
    //    down to the 240px canvas with a fixed 3.9 KB decoder pool.
    const bool rewritable_cdn = media.entity_picture.rfind("http", 0) == 0 &&
        (media.entity_picture.find("mzstatic.com/image/thumb/") != std::string::npos ||
         media.entity_picture.find("y.qq.com/") != std::string::npos ||
         media.entity_picture.find("y.gtimg.cn/") != std::string::npos);
    _data.entity_picture = (rewritable_cdn || media.entity_picture_local.empty())
        ? media.entity_picture
        : media.entity_picture_local;
    _data.entity_picture_local = media.entity_picture_local;
    _data.media_position = media.media_position;
    _data.media_duration = media.media_duration;
    _data.media_position_updated_at = media.media_position_updated_at;
    _data.position_received_ms = millis();
    _data.muted = media.muted;
    // "app_id: tv" means the Arc is playing its HDMI input, not our queue.
    // HA keeps state "playing" and media_title "TV Audio" in that case, which
    // used to be rendered as a normal track with controls that returned 500.
    _data.external_input = media.app_id == "tv" && cfg.queue_source[0] != '\0';
    if (_data.external_input)
    {
        // The play button is the one-tap way back to the queue: keep it up.
        _data.controls_visible = true;
        _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
    }
    if (!_data.volume_dirty)
    {
        _data.volume = media.volume;
    }

    // A new track (page entry counts: the previous page's metadata was
    // cleared) asks the lyrics module for the next LRC. The module
    // deduplicates per artist|title, so repeated state re-reads are free.
    if (!_data.external_input && !_data.title.empty() &&
        (_data.title != previous_title || _data.artist != previous_artist))
    {
        LYRICS::request(_data.title, _data.artist,
                        static_cast<int>(_data.media_duration + 0.5f));
    }
}

const char* AppSonos::_control_entity_id() const
{
    const PageCfg& cfg = _page();
    if (cfg.alt_entity_id[0] != '\0' && _data.alt_source_active)
    {
        return cfg.alt_entity_id;
    }
    return cfg.entity_id;
}

const char* AppSonos::_queue_entity_id() const
{
    /* The MA queue lives on exactly one entity per page. Sonos: the primary
       IS the MA player. HomePod: the MA player is the ALT (qi_ju_shi); the
       primary (qi_ju_shi_2) only mirrors external AirPlay sessions and has
       no queue of its own. */
    const PageCfg& cfg = _page();
    return cfg.alt_entity_id[0] != '\0' ? cfg.alt_entity_id : cfg.entity_id;
}

bool AppSonos::_refresh_album_art()
{
    const std::string key = make_art_key(_data);
    if (key == _data.art_key)
    {
        return false;      // artwork for this track is already on the canvas
    }
    if (_data.view != View::NOW_PLAYING)
    {
        return false;      // the queue page has no cover
    }
    if (static_cast<int32_t>(millis() - _data.art_retry_after_ms) < 0)
    {
        return false;
    }
    if (_data.entity_picture.empty())
    {
        // Nothing to show for this track: fall back to the theme background.
        _data.has_album_art = false;
        _data.art_key = key;
        return true;
    }
    // The fetch needs an HTTP client, a task stack and the JPEG decoder. With
    // less than 16 KB free every attempt fails anyway ("Allocation failed",
    // "could not spawn core-1 art task") and each one stalls the dial.
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < ART_MIN_FREE_HEAP)
    {
        _data.art_retry_after_ms = millis() + 2000;
        // Rate-limited visibility: a silently closed gate looks identical to
        // "cover broken" from the outside (2026-11-12: zero art logs for
        // minutes while the page sat on a cover-less player).
        static uint32_t last_heap_skip_log_ms = 0;
        if (millis() - last_heap_skip_log_ms > 10000)
        {
            last_heap_skip_log_ms = millis();
            ESP_LOGW(ART_TAG, "art skipped: internal heap %u < %u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)ART_MIN_FREE_HEAP);
        }
        return false;
    }

    const bool have_proxy = !_data.entity_picture_local.empty() &&
                            _data.entity_picture_local != _data.entity_picture;
    const int stages = have_proxy ? 3 : 2;
    if (_data.art_stage >= stages)
    {
        _data.art_stage = 0;
    }

    const int used_stage = _data.art_stage;
    const std::string& url = (used_stage == 2) ? _data.entity_picture_local
                                              : _data.entity_picture;
    const bool small = used_stage == 1;
    const bool drew = ALBUM_ART::draw_via_app_cpu(_data.hal->canvas, _page().base_url,
                                                  _page().token, url, small);
    if (drew)
    {
        _data.hal->canvas->fillRectAlpha(0, 0, 240, 240, ALBUM_ART_DARKEN_ALPHA, TFT_BLACK);
        // The previous cover stays on the canvas until this point, so a track
        // change never flashes the theme colour.
        _data.has_album_art = true;
        _data.art_key = key;
        _data.art_stage = 0;
        _data.art_fail_count = 0;
        ESP_LOGI(ART_TAG, "album art rendered (source %d)", used_stage);
        return true;
    }

    // Advance to the next source instead of retrying the same one immediately:
    // the full rendition often gets cut on this link, the small one usually
    // makes it, and the LAN proxy is the last resort.
    ++_data.art_stage;
    if (_data.art_stage < stages)
    {
        _data.art_retry_after_ms = millis() + ART_RETRY_NEXT_SOURCE_MS;
        return false;
    }

    _data.art_stage = 0;
    ++_data.art_fail_count;
    if (_data.art_fail_count >= ART_MAX_FAILURES_PER_TRACK)
    {
        // Give up for this track and keep whatever is on screen.
        _data.art_key = key;
        ESP_LOGW(ART_TAG, "giving up on this cover after %d rounds",
                 _data.art_fail_count);
    }
    else
    {
        _data.art_retry_after_ms = millis() + ART_RETRY_BACKOFF_MS;
    }
    return false;
}

bool AppSonos::_refresh_album_art_snapshot()
{
    const std::string artwork_state_key = make_art_key(_data);
    const bool artwork_changed = _refresh_album_art();
    if (!artwork_changed || !_data.has_album_art)
    {
        return artwork_changed;
    }

    // JPEG streaming can take a moment. Re-read state afterwards to avoid
    // pairing a previous cover with metadata from a newly selected track.
    _refresh_state();
    if (_data.poll_fail_count != 0 || make_art_key(_data) == artwork_state_key)
    {
        return artwork_changed;
    }

    ESP_LOGI(ART_TAG, "media changed while artwork was loading; refreshing cover");
    _data.has_album_art = false;
    _data.art_key.clear();
    return _refresh_album_art() || artwork_changed;
}

float AppSonos::_current_position() const
{
    float position = _data.media_position;
    if (_data.media_state == "playing")
    {
        time_t position_updated_at = 0;
        const time_t now = time(nullptr);
        if (now > 1700000000 &&
            parse_ha_utc_timestamp(_data.media_position_updated_at, &position_updated_at))
        {
            const double elapsed = difftime(now, position_updated_at);
            if (elapsed >= 0.0 && elapsed < 24.0 * 60.0 * 60.0)
            {
                position += static_cast<float>(elapsed);
            }
            else if (_data.position_received_ms != 0)
            {
                position += static_cast<float>(millis() - _data.position_received_ms) / 1000.0f;
            }
        }
        else if (_data.position_received_ms != 0)
        {
            position += static_cast<float>(millis() - _data.position_received_ms) / 1000.0f;
        }
    }
    if (_data.media_duration > 0.0f)
    {
        position = std::min(position, _data.media_duration);
    }
    return std::max(0.0f, position);
}

void AppSonos::onCreate()
{
    _log("onCreate");
    _data.state = State::CONNECTING;
    _data.view = View::NOW_PLAYING;
    _data.page = SONOS::Page::HOMEPOD;   // 默认页 = HOMEPOD (2026-11-12)
    _data.alt_source_active = false;
    _gui.setTabs(PAGE_CFGS[0].label, PAGE_CFGS[1].label,
                 static_cast<int>(_data.page));
    _data.queue.clear();
    _data.queue_message.clear();
    _data.queue_selected_index = 0;
    _data.last_queue_render_ms = 0;
    _data.art_key.clear();
    _data.has_album_art = false;
    _data.art_fail_count = 0;
    _data.art_stage = 0;
    _data.art_retry_after_ms = 0;
    _data.marquee_offset_px = 0;
    _data.last_marquee_render_ms = 0;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.volume_display_until_ms = 0;
    _data.lyrics_index = -1;
    _data.lyrics_state = LYRICS::State::IDLE;
    _data.last_lyrics_check_ms = 0;
    _render();

    if (!WIFI_CONNECT::connect(SONOS_WIFI_SSID, SONOS_WIFI_PASSWORD, 4000))
    {
        _data.state = State::ERROR;
        _data.error_message = "WIFI FAILED";
        _render();
        return;
    }

    _refresh_state();
    if (_data.state == State::ERROR)
    {
        _render();
        return;
    }

    _data.state = State::POLLING;
    _data.last_poll_ms = millis();
    _render();
    if (_refresh_album_art_snapshot())
    {
        _render();
    }
}

void AppSonos::_open_queue()
{
    if (_data.state != State::POLLING || _data.view != View::NOW_PLAYING)
    {
        return;
    }
    if (!_page().has_queue)
    {
        // No browsable queue on this speaker: say it once instead of letting
        // the swipe look broken.
        _data.view = View::QUEUE_ERROR;
        _data.queue_message = "NO MA QUEUE HERE";
        _render();
        return;
    }

    _data.view = View::QUEUE_LOADING;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.volume_display_until_ms = 0;
    _data.queue_message.clear();
    _render();

    if (!MA_API_READY)
    {
        _data.view = View::QUEUE_ERROR;
        _data.queue_message = "SET MA TOKEN";
        _render();
        return;
    }

    // Step 1 (HA): queue header - queue_id, current_index, total count.
    // (Queue owner entity, not the display entity: the HomePod page shows
    // external casts from qi_ju_shi_2 but browses the MA queue on qi_ju_shi.)
    const bool header_ok = HA_CLIENT::get_music_assistant_queue(
        _page().base_url, _page().token, _queue_entity_id(), _data.queue);
    if (!header_ok)
    {
        _data.view = View::QUEUE_ERROR;
        _data.queue_message = _data.queue.truncated ? "QUEUE TOO LARGE"
            : "MA QUEUE UNAVAILABLE";
        if (!_data.queue.truncated)
        {
            HA_CLIENT::log_media_player_entities(_page().base_url, _page().token);
        }
        _render();
        return;
    }

    // Step 2 (MA server): the full item list HA's action does not return.
    // Fetch a window centered on the current track so a long queue still
    // shows what is playing instead of only the first 16 entries.
    uint16_t offset = 0;
    const int total = _data.queue.total_count;
    const int current = _data.queue.current_index;
    if (total > HA_CLIENT::MUSIC_ASSISTANT_QUEUE_MAX_ITEMS && current >= 0)
    {
        const int centered = current - QUEUE_PREVIEW_ROWS;
        const int max_offset = total - HA_CLIENT::MUSIC_ASSISTANT_QUEUE_MAX_ITEMS;
        offset = static_cast<uint16_t>(centered < 0 ? 0
            : (centered > max_offset ? max_offset : centered));
    }
    const bool items_ok = HA_CLIENT::get_music_assistant_queue_items(
        MA_API_URL, MA_TOKEN, _data.queue.queue_id, offset, _data.queue);
    if (!items_ok || _data.queue.item_count == 0)
    {
        _data.view = View::QUEUE_ERROR;
        _data.queue_message = _data.queue.truncated ? "QUEUE TOO LARGE"
            : (_data.queue.item_count == 0 && items_ok ? "QUEUE EMPTY" : "MA QUEUE UNAVAILABLE");
        _render();
        return;
    }

    _data.view = View::QUEUE;
    const int current_in_window = _data.queue.current_index - _data.queue.first_index;
    _data.queue_selected_index = (current_in_window >= 0 &&
                                  current_in_window < _data.queue.item_count)
        ? current_in_window : 0;
    _gui.resetQueueScroll(_data.queue_selected_index);
    _data.last_queue_render_ms = 0;
    _render();
}

void AppSonos::_close_queue()
{
    if (_data.view == View::NOW_PLAYING)
    {
        return;
    }

    _data.view = View::NOW_PLAYING;
    _data.queue_message.clear();
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _render();
}

void AppSonos::_open_lyrics()
{
    if (!LYRICS_READY || _data.state != State::POLLING ||
        _data.view != View::NOW_PLAYING || _data.title.empty() || _data.external_input)
    {
        return;
    }

    // Covers the case where the poll-time request was skipped (low heap):
    // a repeated ask is a no-op once the module has this track.
    LYRICS::request(_data.title, _data.artist,
                    static_cast<int>(_data.media_duration + 0.5f));
    _data.view = View::LYRICS;
    _data.lyrics_index = -1;
    _data.lyrics_state = LYRICS::state();
    _data.last_lyrics_check_ms = 0;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    ESP_LOGI(_tag, "lyrics view open (module state %d, pos %.1fs, dur %.1fs)",
             static_cast<int>(_data.lyrics_state), _current_position(),
             _data.media_duration);
    _render();
}

void AppSonos::_close_lyrics()
{
    if (_data.view != View::LYRICS)
    {
        return;
    }

    _data.view = View::NOW_PLAYING;
    _data.lyrics_index = -1;
    _data.lyrics_state = LYRICS::State::IDLE;
    _render();
}

void AppSonos::_handle_lyrics()
{
    if (_data.state != State::POLLING || _data.view != View::LYRICS ||
        millis() - _data.last_lyrics_check_ms < LYRICS_CHECK_MS)
    {
        return;
    }
    _data.last_lyrics_check_ms = millis();

    const LYRICS::State state = LYRICS::state();
    const int index = state == LYRICS::State::READY
        ? LYRICS::index_for_position(_current_position())
        : -1;
    if (index == _data.lyrics_index && state == _data.lyrics_state)
    {
        return;
    }
    _data.lyrics_state = state;
    _data.lyrics_index = index;
    _render();
}

void AppSonos::_play_selected_queue_item()
{
    if (_data.view != View::QUEUE || _data.queue.item_count == 0 ||
        _data.queue_selected_index < 0 || _data.queue_selected_index >= _data.queue.item_count)
    {
        return;
    }

    const int queue_index = _data.queue.first_index + _data.queue_selected_index;
    const HA_CLIENT::MusicAssistantQueueItem& item = _data.queue.items[_data.queue_selected_index];
    // Primary: MA play_index jumps within the existing queue. Fallback:
    // HA play_media starts the item URI immediately via the integration.
    bool played = HA_CLIENT::play_music_assistant_index(
        MA_API_URL, MA_TOKEN, _data.queue.queue_id, queue_index);
    if (!played)
    {
        played = HA_CLIENT::play_music_assistant_item(
            _page().base_url, _page().token, _queue_entity_id(), item.uri);
    }
    if (!played)
    {
        _data.queue_message = "PLAY FAILED";
        _render();
        return;
    }

    // MA starts the requested URI asynchronously. Return directly to the
    // player view and force the next loop to refresh title/artwork promptly.
    _data.view = View::NOW_PLAYING;
    _data.queue.clear();
    _data.queue_message.clear();
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.last_poll_ms = millis() - POLL_MS;
    _render();
}

bool AppSonos::_handle_encoder_button()
{
    if (_data.hal->encoder.btn.read())
    {
        return false;
    }

    // Press, then wait for the release so the click is consumed exactly once.
    while (!_data.hal->encoder.btn.read())
    {
        delay(5);
    }
    const uint32_t released_ms = millis();

    // Double click = flip between the Sonos and HomePod pages. Watch for a
    // second press inside the window; that is the only reason a single press
    // is not handled immediately.
    bool double_click = false;
    while (millis() - released_ms < DOUBLE_CLICK_MS)
    {
        if (!_data.hal->encoder.btn.read())
        {
            while (!_data.hal->encoder.btn.read())
            {
                delay(5);
            }
            double_click = true;
            break;
        }
        delay(5);
    }

    if (double_click)
    {
        // Works from every state, including the error screen: if one
        // speaker's entity is broken, flipping to the other page is the way
        // to reach a working player without leaving the app.
        _switch_page(_data.page == SONOS::Page::SONOS ? 1 : -1);
        return true;
    }

    // Quitting must never depend on app state: on the error screen (and while
    // connecting) the button used to be swallowed, so a HA failure left the
    // user trapped in Sonos with no way back to the launcher. Same convention
    // as every other app - a single press quits, except in the queue list
    // where it plays the highlighted track.
    if (_data.state == State::POLLING && _data.view == View::QUEUE)
    {
        _play_selected_queue_item();
        return true;
    }

    destroyApp();
    return true;
}

void AppSonos::_handle_encoder()
{
    if (_data.state != State::POLLING || !_data.hal->encoder.wasMoved(true))
    {
        return;
    }

    if (_data.view == View::QUEUE)
    {
        if (_data.queue.item_count == 0)
        {
            return;
        }
        const int step = _data.hal->encoder.getDirection() < 1 ? 1 : -1;
        const int last_index = _data.queue.item_count - 1;
        const int next_index = std::max(0, std::min(last_index,
                                                     _data.queue_selected_index + step));
        if (next_index == _data.queue_selected_index)
        {
            return;
        }

        // The list is center-fixed: moving the selection scrolls the list.
        _data.queue_selected_index = next_index;
        _data.queue_message.clear();
        _render();
        return;
    }

    if (_data.view != View::NOW_PLAYING && _data.view != View::LYRICS)
    {
        return;
    }

    // Dial = volume, as before. Page switching lives on the button's double
    // click, so the two gestures never compete for the same hardware.
    const bool raise = _data.hal->encoder.getDirection() < 1;
    const float step = raise ? VOLUME_STEP : -VOLUME_STEP;
    _data.volume = std::max(0.0f, std::min(1.0f, _data.volume + step));
    // Any upward asking counts, even at 100%: the point is that the user
    // wants sound, which is what clears a mute.
    if (raise)
    {
        _data.volume_up_intent = true;
    }
    _data.volume_dirty = true;
    _data.last_volume_change_ms = millis();
    _data.volume_display_until_ms = millis() + VOLUME_DISPLAY_MS;
    // The lyrics view has no partial-render path; its full render only runs
    // on line changes and volume ticks, so it stays cheap enough here.
    if (_data.view == View::LYRICS)
    {
        _render();
    }
    else
    {
        _render(false);
    }
}

bool AppSonos::_push_volume()
{
    // A muted speaker still accepts volume_level but stays silent, which looks
    // exactly like "volume does nothing". Raising the volume therefore also
    // clears the mute (the Sonos app and iOS remotes behave the same way);
    // lowering it leaves the mute alone, so a deliberately silenced speaker
    // does not suddenly make noise.
    if (_data.muted && _data.volume_up_intent)
    {
        if (HA_CLIENT::set_mute(_page().base_url, _page().token,
                                _control_entity_id(), false))
        {
            _data.muted = false;
        }
    }
    _data.volume_up_intent = false;

    if (!HA_CLIENT::set_volume(_page().base_url, _page().token,
                               _control_entity_id(), _data.volume))
    {
        _data.state = State::ERROR;
        _data.error_message = "VOLUME UPDATE FAILED";
        _render();
        return false;
    }
    _data.volume_dirty = false;
    return true;
}

bool AppSonos::_reclaim_queue()
{
    const PageCfg& cfg = _page();
    if (cfg.queue_source[0] == '\0')
    {
        return false;
    }

    // Take the speaker back from the TV/HDMI input and resume the queue. MA
    // reports "playing" while the Arc sits on its HDMI input, so pressing a
    // control there used to just fail with HTTP 500.
    const bool selected = HA_CLIENT::select_source(cfg.base_url, cfg.token,
                                                   cfg.entity_id, cfg.queue_source);
    if (!selected)
    {
        ESP_LOGW(_tag, "select_source %s failed", cfg.queue_source);
        return false;
    }

    // The TV hands its own mute down over CEC, so a reclaimed speaker would
    // resume playing while still muted (verified on the Arc: playing, muted 1,
    // no sound). Clear it before starting playback.
    if (_data.muted)
    {
        if (HA_CLIENT::set_mute(cfg.base_url, cfg.token, cfg.entity_id, false))
        {
            _data.muted = false;
        }
        else
        {
            ESP_LOGW(_tag, "unmute after reclaim failed");
        }
    }

    HA_CLIENT::call_service(cfg.base_url, cfg.token, "media_player", "media_play",
                            cfg.entity_id);
    _data.external_input = false;
    _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
    // Poll right away: the player needs a moment to report the new source.
    _data.last_poll_ms = millis() - POLL_MS;
    return true;
}

void AppSonos::_handle_volume_debounce()
{
    if (!_data.volume_dirty || millis() - _data.last_volume_change_ms < VOLUME_DEBOUNCE_MS)
    {
        return;
    }

    _push_volume();
}

void AppSonos::_handle_volume_indicator_timeout()
{
    if (_data.volume_display_until_ms == 0 ||
        static_cast<int32_t>(millis() - _data.volume_display_until_ms) < 0)
    {
        return;
    }
    _data.volume_display_until_ms = 0;
    if (_data.view == View::NOW_PLAYING)
    {
        _render(false);
    }
    else if (_data.view == View::LYRICS)
    {
        _render();
    }
}

void AppSonos::_handle_controls_timeout()
{
    // While the TV owns the speaker the play button is the way back to the
    // queue, so it stays on screen instead of fading out.
    if (_data.external_input || !_data.controls_visible || _data.controls_visible_until_ms == 0 ||
        static_cast<int32_t>(millis() - _data.controls_visible_until_ms) < 0)
    {
        return;
    }
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    if (_data.view == View::NOW_PLAYING)
    {
        _render(false);
    }
}

void AppSonos::_handle_touch()
{
    if (!_data.hal->tp.isTouched())
    {
        return;
    }

    _data.hal->tp.update();
    const int start_x = _data.hal->tp.getTouchPointBuffer().x;
    const int start_y = _data.hal->tp.getTouchPointBuffer().y;
    int end_x = start_x;
    int end_y = start_y;
    while (_data.hal->tp.isTouched())
    {
        _data.hal->tp.update();
        end_x = _data.hal->tp.getTouchPointBuffer().x;
        end_y = _data.hal->tp.getTouchPointBuffer().y;
        delay(5);
    }

    if (_data.state == State::ERROR)
    {
        // Bottom strip (where the status screen draws "<") exits to the
        // launcher; a tap anywhere else retries the connection.
        if (start_y >= STATUS_EXIT_TOP_Y)
        {
            destroyApp();
        }
        else
        {
            onCreate();
        }
        return;
    }
    if (_data.state != State::POLLING)
    {
        return;
    }

    const int delta_x = end_x - start_x;
    const int delta_y = end_y - start_y;
    const bool horizontal_swipe = std::abs(delta_x) >= SWIPE_DISTANCE &&
                                  std::abs(delta_x) > std::abs(delta_y);
    const bool vertical_swipe = std::abs(delta_y) >= SWIPE_DISTANCE &&
                                std::abs(delta_y) > std::abs(delta_x);
    if (horizontal_swipe)
    {
        if (_data.view == View::NOW_PLAYING && delta_x < 0)
        {
            _open_queue();
        }
        else if (_data.view != View::NOW_PLAYING && delta_x > 0)
        {
            _close_queue();
        }
        return;
    }

    // The dial flips pages, so volume lives on a vertical swipe: up is louder,
    // roughly VOLUME_STEP per half swipe distance.
    if (vertical_swipe)
    {
        if (_data.view != View::NOW_PLAYING && _data.view != View::LYRICS)
        {
            return;
        }
        const int steps = std::max(1, std::abs(delta_y) / (SWIPE_DISTANCE / 2));
        const float delta = VOLUME_STEP * static_cast<float>(steps);
        const bool raise = delta_y < 0;
        _data.volume = std::max(0.0f, std::min(1.0f,
            raise ? _data.volume + delta : _data.volume - delta));
        if (raise)
        {
            _data.volume_up_intent = true;
        }
        _data.volume_dirty = true;
        _data.last_volume_change_ms = millis();
        _data.volume_display_until_ms = millis() + VOLUME_DISPLAY_MS;
        if (_data.view == View::LYRICS)
        {
            _render();
        }
        else
        {
            _render(false);
        }
        return;
    }

    // The queue page is encoder- and touch-driven: a stationary tap plays
    // the highlighted track right away.
    if (_data.view == View::QUEUE)
    {
        _play_selected_queue_item();
        return;
    }
    // Any stationary tap on the lyrics page goes back to the player (a
    // rightward swipe does the same via the queue branch above).
    if (_data.view == View::LYRICS)
    {
        _close_lyrics();
        return;
    }
    if (_data.view != View::NOW_PLAYING)
    {
        return;
    }

    // The title/artist rows are the lyrics affordance: they toggle the
    // lyrics view whether or not the controls are up. Without lyrics
    // configured the band keeps the old show/hide-controls behaviour.
    if (LYRICS_READY && start_y >= LYRICS_BAND_TOP && start_y <= LYRICS_BAND_BOTTOM)
    {
        _open_lyrics();
        return;
    }

    if (!_data.controls_visible)
    {
        _data.controls_visible = true;
        _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
        _render(false);
        return;
    }

    const char* service = nullptr;
    if (start_y >= 98 && start_y <= 142)
    {
        if (start_x >= 38 && start_x <= 82)
        {
            service = "media_previous_track";
        }
        else if (start_x >= 98 && start_x <= 142)
        {
            service = "media_play_pause";
        }
        else if (start_x >= 158 && start_x <= 202)
        {
            service = "media_next_track";
        }
    }

    if (service == nullptr)
    {
        _data.controls_visible = false;
        _data.controls_visible_until_ms = 0;
        _render(false);
    }
    else if (_data.external_input)
    {
        // Any control tap while the TV owns the speaker means "give me my
        // music back": switch the input back to the MA queue and play.
        _reclaim_queue();
    }
    else if (!HA_CLIENT::call_service(_page().base_url, _page().token,
                                      "media_player", service,
                                      _control_entity_id()))
    {
        // A control can legitimately fail (MA answers 500 when there is no
        // queue to act on). Do not blank the whole app into the error screen
        // for that - re-read the state shortly instead.
        ESP_LOGW(_tag, "%s failed", service);
        _data.last_poll_ms = millis() - POLL_MS;
    }
    else
    {
        _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
        _data.last_poll_ms = millis() - POLL_MS;
    }
}

void AppSonos::_handle_poll()
{
    const bool recovering = _data.state == State::ERROR;
    // LYRICS keeps polling: a track change while reading must refresh the
    // lines (the cover refresh skips itself on non-player views).
    if ((_data.state != State::POLLING && !recovering) ||
        (_data.view != View::NOW_PLAYING && _data.view != View::LYRICS) ||
        millis() - _data.last_poll_ms < POLL_MS)
    {
        return;
    }

    _data.last_poll_ms = millis();
    if (recovering)
    {
        // An HA/network/speaker blip should heal by itself instead of
        // parking the app on the error screen until someone taps it.
        _refresh_state();
        if (_data.state == State::ERROR)
        {
            return;
        }
        _data.state = State::POLLING;
        _data.poll_fail_count = 0;
        _data.last_marquee_render_ms = millis();
        // The status screen painted over the panel, and the lyrics view has
        // no cover underneath: land back on the player view.
        _data.view = View::NOW_PLAYING;
        _data.lyrics_index = -1;
        _data.has_album_art = false;
        _data.art_key.clear();
        // The status screen painted over the cover canvas, so force a reload
        // instead of keeping has_album_art for pixels that no longer exist.
        _data.has_album_art = false;
        _data.art_key.clear();
        _render();
        if (_refresh_album_art_snapshot())
        {
            _render();
        }
        return;
    }

    const std::string old_title = _data.title;
    const std::string old_artist = _data.artist;
    const bool old_muted = _data.muted;
    const bool old_external = _data.external_input;
    _refresh_state();

    /* Paint the new metadata BEFORE the artwork. The cover is a ~200 KB LAN
       download plus a JPEG decode, and doing that first made every track
       change sit on the previous frame for hundreds of milliseconds (the
       ai-passport player updates the text immediately and drops the cover in
       afterwards). 2026-10-22 */
    const bool metadata_changed = old_title != _data.title || old_artist != _data.artist ||
                                  old_muted != _data.muted ||
                                  old_external != _data.external_input;
    if (metadata_changed)
    {
        if (_data.view == View::LYRICS)
        {
            // Drop the previous track's lines at once; the next lyrics tick
            // flips the view to LOADING/READY for the new one.
            _data.lyrics_index = -1;
            _data.lyrics_state = LYRICS::state();
        }
        _render();
    }

    // Cover art last; _refresh_album_art_snapshot() may also re-read the state
    // when the track changed while the JPEG was in flight.
    const bool background_changed = _refresh_album_art_snapshot();
    const bool late_metadata_changed = old_title != _data.title || old_artist != _data.artist;
    if (background_changed || late_metadata_changed)
    {
        _render();
    }
}

void AppSonos::_handle_queue_anim()
{
    // Keep repainting the center-fixed list while its easing runs, at a
    // light ~30 FPS instead of every onRunning pass.
    if (_data.state != State::POLLING || _data.view != View::QUEUE ||
        _gui.queueScrollSettled() || millis() - _data.last_queue_render_ms < 33)
    {
        return;
    }
    _data.last_queue_render_ms = millis();
    _render();
}

void AppSonos::_handle_title_marquee()
{
    if (_data.state != State::POLLING || _data.view != View::NOW_PLAYING ||
        !_gui.titleNeedsMarquee(_data.title) ||
        millis() - _data.last_marquee_render_ms < MARQUEE_REFRESH_MS)
    {
        return;
    }
    _data.last_marquee_render_ms = millis();
    _data.marquee_offset_px += 2;
    _gui.renderTitleMarquee(_data.title, _data.marquee_offset_px);
}

void AppSonos::_handle_progress()
{
    if (_data.state != State::POLLING ||
        (_data.view != View::NOW_PLAYING && _data.view != View::LYRICS) ||
        _data.media_state != "playing" ||
        _data.media_duration <= 0.0f ||
        millis() - _data.last_progress_render_ms < PROGRESS_REFRESH_MS)
    {
        return;
    }
    _data.last_progress_render_ms = millis();
    if (_data.view == View::LYRICS)
    {
        // Ring-only partial update; the lyrics text repaints on line change.
        _gui.renderLyricsRing(_current_position(), _data.media_duration);
    }
    else
    {
        _render(false);
    }
}

void AppSonos::_render(bool full_frame)
{
    if (_data.state == State::CONNECTING)
    {
        _gui.renderStatus("CONNECTING...", _page().label);
        return;
    }
    if (_data.state == State::ERROR)
    {
        _gui.renderStatus(_data.error_message, "TAP TO RETRY");
        return;
    }

    if (_data.view == View::QUEUE_LOADING)
    {
        _gui.renderQueueLoading();
        return;
    }
    if (_data.view == View::QUEUE_ERROR)
    {
        _gui.renderQueueError(_data.queue_message);
        return;
    }
    if (_data.view == View::QUEUE)
    {
        _gui.renderQueue(_data.queue, _data.queue_selected_index, _data.queue_message);
        return;
    }

    const int volume_percent = static_cast<int>(_data.volume * 100.0f + 0.5f);
    const float position_seconds = _current_position();
    const bool show_volume = _data.volume_display_until_ms != 0 &&
                             static_cast<int32_t>(millis() - _data.volume_display_until_ms) < 0;
    if (_data.view == View::LYRICS)
    {
        std::string previous_line;
        std::string current_line;
        std::string next_line;
        if (_data.lyrics_index >= 0)
        {
            LYRICS::line(_data.lyrics_index - 1, previous_line);
            LYRICS::line(_data.lyrics_index, current_line);
            LYRICS::line(_data.lyrics_index + 1, next_line);
        }
        _gui.renderLyrics(_data.title, previous_line, current_line, next_line,
                          _data.lyrics_state, volume_percent, show_volume,
                          _data.muted, _data.external_input, position_seconds,
                          _data.external_input ? 0.0f : _data.media_duration);
        return;
    }
    if (full_frame)
    {
        _gui.renderPlayingWithOverlay(_data.title, _data.artist, _data.has_album_art,
                                      _data.media_state == "playing" && !_data.external_input,
                                      volume_percent,
                                      position_seconds,
                                      _data.external_input ? 0.0f : _data.media_duration,
                                      _data.controls_visible, show_volume,
                                      _data.marquee_offset_px, _data.muted,
                                      _data.external_input);
    }
    else
    {
        _gui.renderBottomOverlay(volume_percent,
                                 _data.media_state == "playing" && !_data.external_input,
                                 position_seconds,
                                 _data.external_input ? 0.0f : _data.media_duration,
                                 _data.controls_visible, show_volume, _data.muted,
                                 _data.external_input);
    }
}

void AppSonos::onRunning()
{
    if (_handle_encoder_button())
    {
        return;
    }

    _handle_encoder();
    _handle_volume_debounce();
    _handle_volume_indicator_timeout();
    _handle_controls_timeout();
    _handle_touch();
    _handle_poll();
    _handle_title_marquee();
    _handle_queue_anim();
    _handle_progress();
    _handle_lyrics();
}

void AppSonos::onDestroy()
{
    _log("onDestroy");
    // Stand the lyrics fetch down first (bounded ~200 ms wait) so its
    // transient buffers do not trip the launcher's exit leak check.
    LYRICS::reset();
    _data.hal->canvas->setTextSize(1);
}
