/**
 * @file app_homepod.cpp
 */
#include "app_homepod.h"
#include "../common_define.h"
#include "../utilities/album_art_stream/album_art_stream.h"
#include "../utilities/ha_client/ha_client.h"
#include "../utilities/wifi_connect_wrap/wifi_connect_wrap.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "esp_log.h"

using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::HOMEPOD;

namespace
{
    constexpr uint32_t POLL_MS = 3000;
    constexpr uint32_t PROGRESS_REFRESH_MS = 500;
    constexpr uint32_t MARQUEE_REFRESH_MS = 250;
    constexpr uint32_t VOLUME_DEBOUNCE_MS = 400;
    constexpr uint32_t VOLUME_DISPLAY_MS = 1200;
    constexpr uint32_t CONTROLS_DISPLAY_MS = 3000;
    constexpr float VOLUME_STEP = 0.05f;
    constexpr uint8_t ALBUM_ART_DARKEN_ALPHA = 70;
    static const char* ART_TAG = "homepod_art";

    bool is_airplay_source_label(const std::string& value)
    {
        // This is a transport/source description, not a performer. It used
        // to be rendered as the singer whenever MA did not expose a track
        // artist for an AirPlay session.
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

    std::string make_art_key(const HOMEPOD::Data_t& data)
    {
        // Music Assistant can rotate signed URLs and fill artist/album fields at
        // different times. A new title is the reliable track boundary here;
        // keying more broadly would reconnect HTTPS and re-decode the same
        // cover every poll, exhausting the M5Dial's fragmented internal RAM.
        return data.title.empty() ? "(no-title)" : data.title;
    }

    // Home Assistant reports the media position at media_position_updated_at,
    // rather than continuously updating media_position. Convert its UTC ISO
    // timestamp without depending on the device's local timezone.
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
        // The HA API normally sends +00:00. Supporting a numeric offset also
        // keeps the estimate correct if an integration returns local ISO time.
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

void AppHomePod::onSetup()
{
    setAppName("AppHomePod");
    setAllowBgRunning(false);
    _data = HOMEPOD::Data_t{};
    _data.hal = static_cast<HAL::HAL*>(getUserData());
}


void AppHomePod::_refresh_state()
{
    HA_CLIENT::MediaPlayerState media = HA_CLIENT::get_state(
        HOMEPOD_HA_BASE_URL, HOMEPOD_HA_TOKEN, HOMEPOD_ENTITY_ID);

#if defined(HOMEPOD_DIRECT_ENTITY_ID)
    // Playback can bypass MA (e.g. Mac Music app streaming straight to the
    // speaker): the MA entity idles while the direct entity plays. Follow
    // whichever source is actually playing; MA keeps priority on ties.
    if (!media.ok || (media.state != "playing" && media.state != "paused"))
    {
        HA_CLIENT::MediaPlayerState direct = HA_CLIENT::get_state(
            HOMEPOD_HA_BASE_URL, HOMEPOD_HA_TOKEN, HOMEPOD_DIRECT_ENTITY_ID);
        if (direct.ok && (direct.state == "playing" || direct.state == "paused"))
        {
            media = direct;
            _data.direct_source_active = true;
        }
        else
        {
            _data.direct_source_active = false;
        }
    }
    else
    {
        _data.direct_source_active = false;
    }
#endif

    if (!media.ok)
    {
        _data.poll_fail_count++;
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
    const std::string artist = performer_from(media);

    _data.media_state = media.state;
    _data.title = media.title;
    _data.artist = artist;
    _data.album = media.album;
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

const char* AppHomePod::_control_entity_id() const
{
#if defined(HOMEPOD_DIRECT_ENTITY_ID)
    if (_data.direct_source_active)
    {
        return HOMEPOD_DIRECT_ENTITY_ID;
    }
#endif
    return HOMEPOD_ENTITY_ID;
}

bool AppHomePod::_refresh_album_art()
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

    // External covers can be HTTPS; the fetch + decode must run on
    // core 1 - see ALBUM_ART::draw_via_app_cpu.
    if (ALBUM_ART::draw_via_app_cpu(_data.hal->canvas, HOMEPOD_HA_BASE_URL,
                                    HOMEPOD_HA_TOKEN, _data.entity_picture))
    {
        // A single transparent layer keeps the full cover visible while
        // making text readable. It is not repeated during progress ticks.
        _data.hal->canvas->fillRectAlpha(0, 0, 240, 240, ALBUM_ART_DARKEN_ALPHA, TFT_BLACK);
        _data.has_album_art = true;
        _data.art_key = key;
        ESP_LOGI(ART_TAG, "album art rendered");
        return true;
    }

    ESP_LOGW(ART_TAG, "album-art JPEG decode failed");
    // Do not cache the failed key: the next HA poll can retry a transient
    // proxy/network failure.
    _data.art_key.clear();
    return true;
}

bool AppHomePod::_refresh_album_art_snapshot()
{
    const std::string artwork_state_key = make_art_key(_data);
    const bool artwork_changed = _refresh_album_art();
    if (!artwork_changed || !_data.has_album_art)
    {
        return artwork_changed;
    }

    // Artwork can take several seconds to stream. Re-read HA afterwards so
    // the title, artist, and cover always come from one media-state snapshot.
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

float AppHomePod::_current_position() const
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
            // A future or implausibly stale timestamp should never make the
            // progress ring jump backwards; use the local polling fallback.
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

void AppHomePod::onCreate()
{
    _log("onCreate");

    _data.state = State::CONNECTING;
    _data.art_key.clear();
    _data.has_album_art = false;
    _data.marquee_offset_px = 0;
    _data.last_marquee_render_ms = 0;
    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _data.volume_display_until_ms = 0;
    _render();

    if (!WIFI_CONNECT::connect(HOMEPOD_WIFI_SSID, HOMEPOD_WIFI_PASSWORD, 4000))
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
    // Show metadata immediately after HA state arrives. Artwork streaming can
    // take longer, but it no longer keeps the user on CONNECTING.
    _render();

    if (_refresh_album_art_snapshot())
    {
        _render();
    }
}

void AppHomePod::_handle_encoder()
{
    if (_data.state != State::POLLING || !_data.hal->encoder.wasMoved(true))
    {
        return;
    }

    float step = _data.hal->encoder.getDirection() < 1 ? VOLUME_STEP : -VOLUME_STEP;
    _data.volume += step;
    if (_data.volume < 0.0f) _data.volume = 0.0f;
    if (_data.volume > 1.0f) _data.volume = 1.0f;

    _data.volume_dirty = true;
    _data.last_volume_change_ms = millis();
    _data.volume_display_until_ms = millis() + VOLUME_DISPLAY_MS;
    _render(false);
}

void AppHomePod::_handle_volume_debounce()
{
    if (!_data.volume_dirty || millis() - _data.last_volume_change_ms < VOLUME_DEBOUNCE_MS)
    {
        return;
    }

    if (!HA_CLIENT::set_volume(HOMEPOD_HA_BASE_URL, HOMEPOD_HA_TOKEN,
                               _control_entity_id(), _data.volume))
    {
        _data.state = State::ERROR;
        _data.error_message = "VOLUME UPDATE FAILED";
        _render();
        return;
    }

    _data.volume_dirty = false;
}

void AppHomePod::_handle_volume_indicator_timeout()
{
    if (_data.volume_display_until_ms == 0 ||
        static_cast<int32_t>(millis() - _data.volume_display_until_ms) < 0)
    {
        return;
    }

    _data.volume_display_until_ms = 0;
    _render(false);
}

void AppHomePod::_handle_controls_timeout()
{
    if (!_data.controls_visible || _data.controls_visible_until_ms == 0 ||
        static_cast<int32_t>(millis() - _data.controls_visible_until_ms) < 0)
    {
        return;
    }

    _data.controls_visible = false;
    _data.controls_visible_until_ms = 0;
    _render(false);
}

void AppHomePod::_handle_touch()
{
    if (!_data.hal->tp.isTouched())
    {
        return;
    }

    _data.hal->tp.update();
    const int x = _data.hal->tp.getTouchPointBuffer().x;
    const int y = _data.hal->tp.getTouchPointBuffer().y;
    if (_data.state == State::ERROR)
    {
        onCreate();
    }
    else if (_data.state == State::POLLING)
    {
        // A hidden control layer consumes its first tap only to reveal the
        // controls. Once visible, button zones operate playback; tapping any
        // other area hides the layer again.
        if (!_data.controls_visible)
        {
            _data.controls_visible = true;
            _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
            _render(false);
        }
        else
        {
            const char* service = nullptr;
            if (y >= 98 && y <= 142)
            {
                if (x >= 38 && x <= 82)
                {
                    service = "media_previous_track";
                }
                else if (x >= 98 && x <= 142)
                {
                    service = "media_play_pause";
                }
                else if (x >= 158 && x <= 202)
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
            else if (!HA_CLIENT::call_service(HOMEPOD_HA_BASE_URL, HOMEPOD_HA_TOKEN,
                                               "media_player", service,
                                               _control_entity_id()))
            {
                _data.state = State::ERROR;
                _data.error_message = "PLAYBACK UPDATE FAILED";
                _render();
            }
            else
            {
                // Each media action counts as interaction and keeps the
                // controls available for another three seconds.
                _data.controls_visible_until_ms = millis() + CONTROLS_DISPLAY_MS;
                // Poll straight away after a button press so the button icon,
                // title, artwork, and progress source catch up promptly.
                _data.last_poll_ms = millis() - POLL_MS;
            }
        }
    }

    while (_data.hal->tp.isTouched())
    {
        _data.hal->tp.update();
        delay(5);
    }
}

void AppHomePod::_handle_poll()
{
    if (_data.state != State::POLLING || millis() - _data.last_poll_ms < POLL_MS)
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

void AppHomePod::_handle_title_marquee()
{
    if (_data.state != State::POLLING || !_gui.titleNeedsMarquee(_data.title) ||
        millis() - _data.last_marquee_render_ms < MARQUEE_REFRESH_MS)
    {
        return;
    }

    _data.last_marquee_render_ms = millis();
    _data.marquee_offset_px += 2;
    _gui.renderTitleMarquee(_data.title, _data.marquee_offset_px);
}

void AppHomePod::_handle_progress()
{
    if (_data.state != State::POLLING || _data.media_state != "playing" ||
        _data.media_duration <= 0.0f ||
        millis() - _data.last_progress_render_ms < PROGRESS_REFRESH_MS)
    {
        return;
    }

    _data.last_progress_render_ms = millis();
    // Restore and redraw only the dynamic UI strips; cover art is neither
    // re-downloaded nor decoded during playback ticks.
    _render(false);
}

void AppHomePod::_render(bool full_frame)
{
    if (_data.state == State::CONNECTING)
    {
        _gui.renderStatus("CONNECTING...", "AIRPLAY VIA HA");
        return;
    }

    if (_data.state == State::ERROR)
    {
        _gui.renderStatus(_data.error_message, "TAP TO RETRY");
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

void AppHomePod::onRunning()
{
    if (!_data.hal->encoder.btn.read())
    {
        while (!_data.hal->encoder.btn.read())
        {
            delay(5);
        }
        destroyApp();
        return;
    }

    _handle_encoder();
    _handle_volume_debounce();
    _handle_volume_indicator_timeout();
    _handle_controls_timeout();
    _handle_touch();
    _handle_poll();
    _handle_title_marquee();
    _handle_progress();
}

void AppHomePod::onDestroy()
{
    _log("onDestroy");
    _data.hal->canvas->setTextSize(1);
}
