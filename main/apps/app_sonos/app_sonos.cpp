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

using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::SONOS;

namespace
{
    constexpr uint32_t POLL_MS = 3000;
    constexpr uint32_t PROGRESS_REFRESH_MS = 500;
    constexpr uint32_t MARQUEE_REFRESH_MS = 250;
    constexpr uint32_t VOLUME_DEBOUNCE_MS = 400;
    constexpr uint32_t VOLUME_DISPLAY_MS = 1200;
    constexpr uint32_t CONTROLS_DISPLAY_MS = 3000;
    constexpr float VOLUME_STEP = 0.05f;
    constexpr int SWIPE_DISTANCE = 50;
    constexpr int QUEUE_PREVIEW_ROWS = 2;
    constexpr uint8_t ALBUM_ART_DARKEN_ALPHA = 70;
#if defined(SONOS_MA_ENTITY_ID)
    constexpr const char* MUSIC_ASSISTANT_ENTITY_ID = SONOS_MA_ENTITY_ID;
    constexpr bool HAS_DEDICATED_MA_ENTITY = true;
#else
    constexpr const char* MUSIC_ASSISTANT_ENTITY_ID = SONOS_ENTITY_ID;
    constexpr bool HAS_DEDICATED_MA_ENTITY = false;
#endif
#if defined(SONOS_MA_API_URL) && defined(SONOS_MA_API_TOKEN)
    constexpr const char* MA_API_URL = SONOS_MA_API_URL;
    constexpr const char* MA_TOKEN = SONOS_MA_API_TOKEN;
    constexpr bool MA_API_READY = true;
#else
    constexpr const char* MA_API_URL = "";
    constexpr const char* MA_TOKEN = "";
    constexpr bool MA_API_READY = false;
#endif
    static const char* ART_TAG = "sonos_art";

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
    _data.hal = static_cast<HAL::HAL*>(getUserData());
    _data.state = State::CONNECTING;
    _data.view = View::NOW_PLAYING;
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
    _data.last_volume_change_ms = 0;
}

void AppSonos::_refresh_state()
{
    HA_CLIENT::MediaPlayerState media = HA_CLIENT::get_state(
        SONOS_HA_BASE_URL, SONOS_HA_TOKEN, SONOS_ENTITY_ID);

#if defined(SONOS_MA_ENTITY_ID)
    // The native Sonos entity can drop to "unavailable" (router/firmware
    // churn) while the MA player keeps streaming. Follow whichever source
    // is actually playing; the native entity keeps priority when healthy.
    _data.ma_source_active = false;
    if (!media.ok || (media.state != "playing" && media.state != "paused"))
    {
        const HA_CLIENT::MediaPlayerState ma_state = HA_CLIENT::get_state(
            SONOS_HA_BASE_URL, SONOS_HA_TOKEN, SONOS_MA_ENTITY_ID);
        if (ma_state.ok &&
            (ma_state.state == "playing" || ma_state.state == "paused"))
        {
            media = ma_state;
            _data.ma_source_active = true;
        }
    }
#endif
    if (!media.ok)
    {
        ++_data.poll_fail_count;
        if (_data.poll_fail_count >= 3)
        {
            _data.state = State::ERROR;
            _data.error_message = "HOME ASSISTANT OFFLINE";
        }
        return;
    }

    _data.poll_fail_count = 0;
    if (_data.title != media.title)
    {
        _data.marquee_offset_px = 0;
        _data.last_marquee_render_ms = millis();
    }
    _data.media_state = media.state;
    _data.title = media.title;
    _data.artist = media.artist;
    _data.entity_picture = media.entity_picture;
    _data.media_position = media.media_position;
    _data.media_duration = media.media_duration;
    _data.media_position_updated_at = media.media_position_updated_at;
    _data.position_received_ms = millis();
    if (!_data.volume_dirty)
    {
        _data.volume = media.volume;
    }
}

const char* AppSonos::_control_entity_id() const
{
#if defined(SONOS_MA_ENTITY_ID)
    if (_data.ma_source_active)
    {
        return SONOS_MA_ENTITY_ID;
    }
#endif
    return SONOS_ENTITY_ID;
}

bool AppSonos::_refresh_album_art()
{
    const std::string key = make_art_key(_data);
    if (key == _data.art_key)
    {
        return false;
    }

    _data.has_album_art = false;
    if (_data.entity_picture.empty())
    {
        _data.art_key = key;
        return true;
    }

    // External covers (e.g. Music Assistant -> y.qq.com) are HTTPS; the
    // fetch + decode must run on core 1 - see ALBUM_ART::draw_via_app_cpu.
    if (ALBUM_ART::draw_via_app_cpu(_data.hal->canvas, SONOS_HA_BASE_URL,
                                    SONOS_HA_TOKEN, _data.entity_picture))
    {
        _data.hal->canvas->fillRectAlpha(0, 0, 240, 240, ALBUM_ART_DARKEN_ALPHA, TFT_BLACK);
        _data.has_album_art = true;
        _data.art_key = key;
        ESP_LOGI(ART_TAG, "album art rendered");
        return true;
    }

    ESP_LOGW(ART_TAG, "album-art JPEG decode failed");
    // Retry a transient media-proxy failure on the next HA poll.
    _data.art_key.clear();
    return true;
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
    _data.queue.clear();
    _data.queue_message.clear();
    _data.queue_selected_index = 0;
    _data.last_queue_render_ms = 0;
    _data.art_key.clear();
    _data.has_album_art = false;
    _data.marquee_offset_px = 0;
    _data.last_marquee_render_ms = 0;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.volume_display_until_ms = 0;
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
    const bool header_ok = HA_CLIENT::get_music_assistant_queue(
        SONOS_HA_BASE_URL, SONOS_HA_TOKEN, MUSIC_ASSISTANT_ENTITY_ID, _data.queue);
    if (!header_ok)
    {
        _data.view = View::QUEUE_ERROR;
        _data.queue_message = _data.queue.truncated ? "QUEUE TOO LARGE"
            : (HAS_DEDICATED_MA_ENTITY ? "MA QUEUE UNAVAILABLE" : "SET MA PLAYER ID");
        if (!_data.queue.truncated)
        {
            HA_CLIENT::log_media_player_entities(SONOS_HA_BASE_URL, SONOS_HA_TOKEN);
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
            SONOS_HA_BASE_URL, SONOS_HA_TOKEN, MUSIC_ASSISTANT_ENTITY_ID, item.uri);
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

    while (!_data.hal->encoder.btn.read())
    {
        delay(5);
    }

    if (_data.state != State::POLLING)
    {
        return true;
    }
    if (_data.view == View::QUEUE)
    {
        _play_selected_queue_item();
    }
    else if (_data.view == View::NOW_PLAYING)
    {
        destroyApp();
    }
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

    if (_data.view != View::NOW_PLAYING)
    {
        return;
    }

    const float step = _data.hal->encoder.getDirection() < 1 ? VOLUME_STEP : -VOLUME_STEP;
    _data.volume = std::max(0.0f, std::min(1.0f, _data.volume + step));
    _data.volume_dirty = true;
    _data.last_volume_change_ms = millis();
    _data.volume_display_until_ms = millis() + VOLUME_DISPLAY_MS;
    _render(false);
}

void AppSonos::_handle_volume_debounce()
{
    if (!_data.volume_dirty || millis() - _data.last_volume_change_ms < VOLUME_DEBOUNCE_MS)
    {
        return;
    }

    if (!HA_CLIENT::set_volume(SONOS_HA_BASE_URL, SONOS_HA_TOKEN,
                               _control_entity_id(), _data.volume))
    {
        _data.state = State::ERROR;
        _data.error_message = "VOLUME UPDATE FAILED";
        _render();
        return;
    }
    _data.volume_dirty = false;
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
}

void AppSonos::_handle_controls_timeout()
{
    if (!_data.controls_visible || _data.controls_visible_until_ms == 0 ||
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
        onCreate();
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

    // The queue page is encoder- and touch-driven: a stationary tap plays
    // the highlighted track right away.
    if (_data.view == View::QUEUE)
    {
        _play_selected_queue_item();
        return;
    }
    if (_data.view != View::NOW_PLAYING)
    {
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
    else if (!HA_CLIENT::call_service(SONOS_HA_BASE_URL, SONOS_HA_TOKEN,
                                      "media_player", service,
                                      _control_entity_id()))
    {
        _data.state = State::ERROR;
        _data.error_message = "PLAYBACK UPDATE FAILED";
        _render();
    }
    else
    {
        _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
        _data.last_poll_ms = millis() - POLL_MS;
    }
}

void AppSonos::_handle_poll()
{
    if (_data.state != State::POLLING || _data.view != View::NOW_PLAYING ||
        millis() - _data.last_poll_ms < POLL_MS)
    {
        return;
    }

    _data.last_poll_ms = millis();
    const std::string old_title = _data.title;
    const std::string old_artist = _data.artist;
    _refresh_state();
    const bool metadata_changed = old_title != _data.title || old_artist != _data.artist;
    const bool background_changed = _refresh_album_art_snapshot();
    const bool final_metadata_changed = old_title != _data.title || old_artist != _data.artist;
    _render(background_changed || metadata_changed || final_metadata_changed);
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
    if (_data.state != State::POLLING || _data.view != View::NOW_PLAYING ||
        _data.media_state != "playing" ||
        _data.media_duration <= 0.0f ||
        millis() - _data.last_progress_render_ms < PROGRESS_REFRESH_MS)
    {
        return;
    }
    _data.last_progress_render_ms = millis();
    _render(false);
}

void AppSonos::_render(bool full_frame)
{
    if (_data.state == State::CONNECTING)
    {
        _gui.renderStatus("CONNECTING...", "SONOS");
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
    if (full_frame)
    {
        _gui.renderPlayingWithOverlay(_data.title, _data.artist, _data.has_album_art,
                                      _data.media_state == "playing", volume_percent,
                                      position_seconds, _data.media_duration,
                                      _data.controls_visible, show_volume,
                                      _data.marquee_offset_px);
    }
    else
    {
        _gui.renderBottomOverlay(volume_percent, _data.media_state == "playing",
                                 position_seconds, _data.media_duration,
                                 _data.controls_visible, show_volume);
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
}

void AppSonos::onDestroy()
{
    _log("onDestroy");
    _data.hal->canvas->setTextSize(1);
}
