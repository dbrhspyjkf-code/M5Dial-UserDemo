/**
 * @file gui_sonos.cpp
 */
#include "gui_sonos.h"
#include "../../utilities/album_art_stream/album_art_stream.h"
#include <algorithm>
#include <cstdlib>
#include "esp_log.h"
#include <cmath>
#include <cstdio>

namespace
{
    constexpr int SCREEN_CENTER = 120;
    constexpr int TITLE_X = 35;
    constexpr int TITLE_Y = 151;
    constexpr int TITLE_WIDTH = 170;
    constexpr int TITLE_HEIGHT = 30;
    constexpr int ARTIST_Y = 180;
    constexpr int VOLUME_Y = 207;
    // Keep the label's restore tile inside the 117px inner radius. Restoring
    // the prior full-width strip erased the bottom progress ring before its
    // incremental renderer had a reason to repaint it.
    constexpr int VOLUME_REGION_X = 80;
    constexpr int VOLUME_REGION_WIDTH = 80;
    constexpr int VOLUME_REGION_Y = 202;
    constexpr int VOLUME_REGION_HEIGHT = 27;
    // Center-fixed rolling list: the selected row stays mid-screen in a
    // large-font pill; two small-font preview rows sit above and below.
    constexpr int QUEUE_SIDE_ROWS = 2;
    constexpr int QUEUE_ROW_STRIDE = 38;
    constexpr int QUEUE_CENTER_ROW_WIDTH = 208;
    constexpr int BUTTON_Y = 120;
    constexpr int BUTTON_REGION_Y = 100;
    constexpr int BUTTON_REGION_SIZE = 40;
    constexpr int BUTTON_REGION_X[3] = {40, 100, 160};
    constexpr uint16_t BUTTON_GLYPH = 0x0000;
    /* Lyrics view (theme background, progress ring kept). Vertical slots
       stay inside the 117px inner ring radius; the visible chord narrows
       towards the top, so the header title is the most compacted element. */
    constexpr int LYRICS_TITLE_WIDTH = 108;
    constexpr int LYRICS_PREV_Y = 52;
    constexpr int LYRICS_NEXT_Y = 162;
    constexpr int LYRICS_CUR_Y_SINGLE = 100;
    constexpr int LYRICS_CUR_Y_TOP = 86;
    constexpr int LYRICS_CUR_Y_BOTTOM = 114;
    constexpr int LYRICS_CUR_WIDTH = 200;
    constexpr int LYRICS_SIDE_WIDTH = 176;

    enum class PlaybackButton { PREVIOUS, PLAY_PAUSE, NEXT };

    std::string compact_label(lgfx::v1::LGFXBase* canvas, const std::string& text, int max_width)
    {
        if (text.empty() || canvas->textWidth(text.c_str()) <= max_width)
        {
            return text;
        }

        std::string result = text;
        constexpr const char* suffix = "...";
        while (!result.empty() && canvas->textWidth((result + suffix).c_str()) > max_width)
        {
            size_t end = result.size() - 1;
            while (end > 0 && (static_cast<unsigned char>(result[end]) & 0xC0) == 0x80)
            {
                --end;
            }
            result.erase(end);
        }
        return result.empty() ? std::string(suffix) : result + suffix;
    }

    /* Split a lyric line into at most two render rows at a UTF-8 character
       boundary. Truncating lyrics mid-sentence (compact_label) hides words
       the user is trying to sing along with, so overflow wraps instead. */
    void wrap_two_lines(lgfx::v1::LGFXBase* canvas, const std::string& text,
                        int max_width, std::string& first, std::string& second)
    {
        first = text;
        second.clear();
        if (text.empty() || canvas->textWidth(text.c_str()) <= max_width)
        {
            return;
        }

        size_t split = 0;
        int width = 0;
        size_t i = 0;
        while (i < text.size())
        {
            size_t next = i + 1;
            while (next < text.size() &&
                   (static_cast<unsigned char>(text[next]) & 0xC0) == 0x80)
            {
                ++next;
            }
            width += canvas->textWidth(text.substr(i, next - i).c_str());
            if (width > max_width)
            {
                break;
            }
            split = next;
            i = next;
        }
        if (split == 0)
        {
            first = "...";
            return;
        }
        first = text.substr(0, split);
        while (!first.empty() && first.back() == ' ')
        {
            first.pop_back();
        }
        second = text.substr(split);
        while (!second.empty() && second[0] == ' ')
        {
            second.erase(0, 1);
        }
        if (canvas->textWidth(second.c_str()) > max_width)
        {
            second = compact_label(canvas, second, max_width);
        }
    }

    void draw_playback_button(lgfx::v1::LGFXBase* canvas, int x, int y,
                              PlaybackButton button, bool is_playing)
    {
        constexpr int radius = 18;
        constexpr uint8_t alpha = 80;
        for (int dy = -radius; dy <= radius; ++dy)
        {
            const int half_width = static_cast<int>(std::sqrt(radius * radius - dy * dy));
            canvas->fillRectAlpha(x - half_width, y + dy, half_width * 2 + 1, 1, alpha, TFT_WHITE);
        }

        if (button == PlaybackButton::PREVIOUS)
        {
            canvas->fillRect(x - 8, y - 7, 2, 14, BUTTON_GLYPH);
            canvas->fillTriangle(x - 6, y, x + 3, y - 7, x + 3, y + 7, BUTTON_GLYPH);
            canvas->fillTriangle(x + 1, y, x + 9, y - 7, x + 9, y + 7, BUTTON_GLYPH);
        }
        else if (button == PlaybackButton::NEXT)
        {
            canvas->fillTriangle(x - 8, y - 7, x - 1, y, x - 8, y + 7, BUTTON_GLYPH);
            canvas->fillTriangle(x - 4, y - 7, x + 3, y, x - 4, y + 7, BUTTON_GLYPH);
            canvas->fillRect(x + 5, y - 7, 2, 14, BUTTON_GLYPH);
        }
        else if (is_playing)
        {
            canvas->fillRect(x - 5, y - 7, 3, 14, BUTTON_GLYPH);
            canvas->fillRect(x + 2, y - 7, 3, 14, BUTTON_GLYPH);
        }
        else
        {
            canvas->fillTriangle(x - 4, y - 8, x - 4, y + 8, x + 8, y, BUTTON_GLYPH);
        }
    }

    std::string display_title(const std::string& title)
    {
        return title.empty() ? "(nothing playing)" : title;
    }

    bool title_needs_marquee(lgfx::v1::LGFXBase* canvas, const std::string& title)
    {
        canvas->setFont(GUI_FONT_CN_BIG);
        canvas->setTextSize(1.0f);
        return canvas->textWidth(display_title(title).c_str()) > TITLE_WIDTH;
    }

    void draw_title_line(lgfx::v1::LGFXBase* canvas, const std::string& title, int offset_px)
    {
        const std::string raw_title = display_title(title);
        canvas->setTextColor(TFT_WHITE);
        canvas->setFont(GUI_FONT_CN_BIG);
        canvas->setTextSize(1.0f);
        const int title_width = canvas->textWidth(raw_title.c_str());
        if (title_width <= TITLE_WIDTH)
        {
            canvas->drawCenterString(raw_title.c_str(), SCREEN_CENTER, TITLE_Y);
            return;
        }

        constexpr const char* gap = "     ";
        const std::string scrolling_text = raw_title + gap + raw_title;
        const int cycle_width = title_width + canvas->textWidth(gap);
        canvas->setClipRect(TITLE_X, TITLE_Y, TITLE_WIDTH, TITLE_HEIGHT);
        canvas->drawString(scrolling_text.c_str(), TITLE_X - (offset_px % cycle_width), TITLE_Y);
        canvas->clearClipRect();
    }

    void draw_metadata(lgfx::v1::LGFXBase* canvas, const std::string& title,
                       const std::string& artist, int title_marquee_offset)
    {
        draw_title_line(canvas, title, title_marquee_offset);
        if (artist.empty())
        {
            return;
        }
        canvas->setTextColor(TFT_WHITE);
        canvas->setFont(GUI_FONT_CN_SMALL);
        canvas->setTextSize(1.0f);
        const std::string display_artist = compact_label(canvas, artist, TITLE_WIDTH);
        canvas->drawCenterString(display_artist.c_str(), SCREEN_CENTER, ARTIST_Y);
    }

    /* The bottom line is shared: the active page's name by default, the volume
       percentage while the user is adjusting it, and MUTED while the speaker
       is silenced. Keeping the page indicator here (instead of a header band)
       leaves the cover art untouched - a band across the top cut through the
       artwork's own title text. */
    constexpr int STATUS_PAGE = 0;
    constexpr int STATUS_VOLUME = 1;
    constexpr int STATUS_MUTED = 2;
    constexpr int STATUS_EXTERNAL_INPUT = 3;

    int status_kind(bool show_volume, bool muted, bool external_input)
    {
        if (show_volume)
        {
            return STATUS_VOLUME;
        }
        // An HDMI/外部 input explains both "no sound" and "controls do
        // nothing", so it outranks the page name and the mute flag.
        return external_input ? STATUS_EXTERNAL_INPUT : (muted ? STATUS_MUTED : STATUS_PAGE);
    }

    void draw_dynamic_overlays(lgfx::v1::LGFXBase* canvas, int volume_percent,
                               bool is_playing, bool show_controls, bool show_volume,
                               const std::string& page_label, bool draw_status, bool muted,
                               bool external_input)
    {
        if (show_controls)
        {
            canvas->setTextSize(1);
            draw_playback_button(canvas, 60, BUTTON_Y, PlaybackButton::PREVIOUS, is_playing);
            draw_playback_button(canvas, 120, BUTTON_Y, PlaybackButton::PLAY_PAUSE, is_playing);
            draw_playback_button(canvas, 180, BUTTON_Y, PlaybackButton::NEXT, is_playing);
        }
        if (show_volume)
        {
            canvas->setFont(GUI_FONT_CN_SMALL);
            canvas->setTextSize(1.0f);
            canvas->setTextColor(TFT_WHITE);
            char volume[16];
            snprintf(volume, sizeof(volume), "VOL %d%%", volume_percent);
            canvas->drawCenterString(volume, SCREEN_CENTER, VOLUME_Y);
        }
        else if (draw_status)
        {
            canvas->setFont(GUI_FONT_CN_SMALL);
            canvas->setTextSize(1.0f);
            if (external_input)
            {
                // HA keeps reporting "playing"/"TV Audio" while the TV owns
                // the amp; say what the input really is instead.
                canvas->setTextColor(TFT_RED);
                canvas->drawCenterString("TV INPUT", SCREEN_CENTER, VOLUME_Y);
            }
            else if (muted)
            {
                // A muted speaker accepts volume changes and stays silent;
                // without this the app looks broken ("volume does nothing").
                canvas->setTextColor(TFT_RED);
                canvas->drawCenterString("MUTED", SCREEN_CENTER, VOLUME_Y);
            }
            else if (!page_label.empty())
            {
                // Dimmer than the title: a status line, not track metadata.
                canvas->setTextColor(0xBDF7);
                canvas->drawCenterString(
                    compact_label(canvas, page_label, VOLUME_REGION_WIDTH).c_str(),
                    SCREEN_CENTER, VOLUME_Y);
            }
        }
    }
}

GUI_Sonos::~GUI_Sonos()
{
    // The restore buffer is the static cover staging buffer, so only the
    // sprites' references have to be dropped.
    _marquee_sprite.setBuffer(nullptr, MARQUEE_WIDTH, MARQUEE_HEIGHT);
    _queue_strip.setBuffer(nullptr, 240, QUEUE_STRIP_HEIGHT);
}

void GUI_Sonos::init()
{
    if (_restore_buffer == nullptr)
    {
        // Share ALBUM_ART's static staging buffer (24 KB): no heap allocation,
        // cannot fail, and it is never needed for a cover at the same moment a
        // frame is being restored. Saves 12.9 KB of a very tight heap.
        size_t bytes = 0;
        uint8_t* shared = ALBUM_ART::staging_buffer(&bytes);
        _restore_buffer = reinterpret_cast<uint16_t*>(shared);
        const int pixels = static_cast<int>(bytes / sizeof(uint16_t));
        _restore_pixels = pixels < static_cast<int>(RESTORE_BUFFER_PIXELS)
                              ? pixels : static_cast<int>(RESTORE_BUFFER_PIXELS);
        ESP_LOGI("sonos_gui", "restore buffer: %d px (shared, %s)",
                 _restore_pixels,
                 _restore_pixels >= static_cast<int>(RESTORE_BUFFER_PIXELS)
                     ? "queue strips" : "restores only");
    }

    // The small marquee Sprite reuses the same compact transfer buffer, which
    // avoids any second 240x240 image allocation while cover decoding runs.
    _marquee_sprite.setColorDepth(16);
    _marquee_sprite.setBuffer(_restore_buffer, MARQUEE_WIDTH, MARQUEE_HEIGHT);
    _marquee_sprite_ready = _restore_buffer != nullptr &&
                            _marquee_sprite.getBuffer() != nullptr;

    // Queue strips share that buffer too (queue and marquee never render at
    // the same time): 240*27 == RESTORE_BUFFER_PIXELS exactly.
    _queue_strip.setColorDepth(16);
    _queue_strip_ready = _restore_buffer != nullptr &&
                         _restore_pixels >= static_cast<int>(RESTORE_BUFFER_PIXELS);
    _queue_strip.setBuffer(_queue_strip_ready ? _restore_buffer : nullptr,
                           240, QUEUE_STRIP_HEIGHT);
    _queue_strip_ready = _queue_strip_ready && _queue_strip.getBuffer() != nullptr;
}

void GUI_Sonos::setTabs(const std::string& left, const std::string& right, int activeIndex)
{
    _tab_left = left;
    _tab_right = right;
    _active_tab = activeIndex == 1 ? 1 : 0;
}

const std::string& GUI_Sonos::_activePageLabel() const
{
    return _active_tab == 1 ? _tab_right : _tab_left;
}

void GUI_Sonos::renderStatus(const std::string& line1, const std::string& line2)
{
    _canvas->fillScreen(_theme_color);
    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->setTextSize(1.0f);
    _canvas->drawCenterString(compact_label(_canvas, line1, 200).c_str(), SCREEN_CENTER, 105);
    _canvas->drawCenterString(compact_label(_canvas, line2, 200).c_str(), SCREEN_CENTER, 135);
    _canvas->setFont(GUI_FONT_CN_BIG);
    _draw_quit_button();
    _canvas->pushSprite(0, 0);
}

void GUI_Sonos::renderQueueError(const std::string& message)
{
    // Direct to panel; never overwrite the cover canvas (see renderQueue).
    auto* target = _canvas->getParent();
    target->fillScreen(_theme_color);
    target->setFont(GUI_FONT_CN_SMALL);
    target->setTextSize(1.0f);
    target->setTextColor(TFT_WHITE);
    target->drawCenterString("QUEUE", SCREEN_CENTER, 14);
    target->setTextColor(TFT_RED);
    target->drawCenterString(compact_label(target, message, 210).c_str(), SCREEN_CENTER, 107);
    target->setTextColor(0xBDF7);
    // y=215 sits outside the visible circle at that width; 200 keeps the
    // whole hint legible.
    target->drawCenterString("SWIPE RIGHT TO GO BACK", SCREEN_CENTER, 200);
}

void GUI_Sonos::renderQueueLoading()
{
    // Queue views draw straight to the panel: the canvas sprite must keep
    // holding the streamed cover so returning to the player restores it.
    auto* target = _canvas->getParent();
    target->fillScreen(_theme_color);
    target->setFont(GUI_FONT_CN_SMALL);
    target->setTextSize(1.0f);
    target->setTextColor(TFT_WHITE);
    target->drawCenterString("QUEUE", SCREEN_CENTER, 14);
    target->drawCenterString("LOADING QUEUE...", SCREEN_CENTER, 107);
    target->drawCenterString("SWIPE RIGHT TO GO BACK", SCREEN_CENTER, 200);
}

void GUI_Sonos::resetQueueScroll(int selectedIndex)
{
    _queue_scroll_pos = static_cast<float>(selectedIndex);
    _queue_scroll_target = selectedIndex;
}

bool GUI_Sonos::queueScrollSettled() const
{
    return std::fabs(static_cast<float>(_queue_scroll_target) - _queue_scroll_pos) < 0.02f;
}

void GUI_Sonos::renderQueue(const HA_CLIENT::MusicAssistantQueueResult& queue, int selectedIndex,
                            const std::string& message)
{
    // Factory-style easing: the whole list glides so the selection ends up
    // fixed at screen center (exponential ease-out, ~5 ticks to settle).
    _queue_scroll_target = selectedIndex;
    const float target = static_cast<float>(selectedIndex);
    const float diff = target - _queue_scroll_pos;
    if (diff > 0.01f || diff < -0.01f)
    {
        _queue_scroll_pos += diff * 0.35f;
    }
    else
    {
        _queue_scroll_pos = target;
    }

    // Header and footer are static during scrolling; only the list band
    // animates, so compose that band off-screen and push it in two strips.
    auto* panel = _canvas->getParent();
    panel->fillRect(0, 0, 240, QUEUE_BAND_TOP, _theme_color);
    panel->setFont(GUI_FONT_CN_SMALL);
    panel->setTextSize(1.0f);
    panel->setTextColor(TFT_WHITE);
    // Round 240x240 panel: at y=14 only x ~64..176 is visible, so the old
    // corner-aligned "QUEUE" (x=14) and counter (right-aligned at 226) showed
    // up as two white dots. Centre the position readout instead - it is the
    // only information needed here and it fits the visible chord.
    char count[24];
    snprintf(count, sizeof(count), "%u/%u",
             static_cast<unsigned>(queue.first_index + selectedIndex + 1),
             static_cast<unsigned>(queue.total_count));
    panel->drawCenterString(count, SCREEN_CENTER, 14);

    const int first = std::max(0, static_cast<int>(std::floor(_queue_scroll_pos))
                                    - QUEUE_SIDE_ROWS - 1);
    const int last = std::min(static_cast<int>(queue.item_count) - 1,
                              static_cast<int>(std::ceil(_queue_scroll_pos))
                                  + QUEUE_SIDE_ROWS + 1);

    auto draw_row = [&](lgfx::v1::LGFXBase* dst, int band_top,
                        const HA_CLIENT::MusicAssistantQueueItem& item,
                        int row_center_y, float distance)
    {
        if (distance < 0.6f)
        {
            // Highlight pill rides with the item while it glides to center.
            const int pill_top = row_center_y - 23;
            dst->fillSmoothRoundRect(SCREEN_CENTER - QUEUE_CENTER_ROW_WIDTH / 2,
                                     pill_top - band_top, QUEUE_CENTER_ROW_WIDTH, 46, 10,
                                     TFT_WHITE);
            dst->setFont(GUI_FONT_CN_BIG);
            dst->setTextSize(1.0f);
            dst->setTextColor(TFT_BLACK);
            const std::string title = compact_label(dst, item.title, 190);
            // Without an artist line, center the 24px title vertically in
            // the 46px pill instead of leaving dead space below it.
            const int title_y = item.artist[0] != '\0' ? pill_top + 2 : pill_top + 11;
            dst->drawCenterString(title.c_str(), SCREEN_CENTER, title_y - band_top);
            if (item.artist[0] != '\0')
            {
                dst->setFont(GUI_FONT_CN_SMALL);
                dst->setTextColor(0x4208);
                const std::string artist = compact_label(dst, item.artist, 190);
                dst->drawCenterString(artist.c_str(), SCREEN_CENTER, pill_top + 28 - band_top);
            }
        }
        else
        {
            dst->setFont(GUI_FONT_CN_SMALL);
            dst->setTextSize(1.0f);
            dst->setTextColor(distance < 1.6f ? 0xBDF7 : 0x7BEF);
            const std::string title = compact_label(dst, item.title,
                                                    distance < 1.6f ? 190 : 160);
            dst->drawCenterString(title.c_str(), SCREEN_CENTER, row_center_y - 8 - band_top);
        }
    };

    if (_queue_strip_ready)
    {
        for (int strip = 0; strip < QUEUE_STRIP_COUNT; ++strip)
        {
            const int band_top = QUEUE_BAND_TOP + strip * QUEUE_STRIP_HEIGHT;
            const int band_bottom = band_top + QUEUE_STRIP_HEIGHT;
            _queue_strip.fillScreen(_theme_color);
            for (int index = first; index <= last; ++index)
            {
                const float delta = static_cast<float>(index) - _queue_scroll_pos;
                const int row_center_y = SCREEN_CENTER + static_cast<int>(delta * QUEUE_ROW_STRIDE);
                const float distance = std::fabs(delta);
                const int row_top = distance < 0.6f ? row_center_y - 23 : row_center_y - 8;
                const int row_bottom = distance < 0.6f ? row_center_y + 23 : row_center_y + 8;
                if (row_top < band_bottom && row_bottom > band_top)
                {
                    draw_row(&_queue_strip, band_top, queue.items[index], row_center_y,
                             distance);
                }
            }
            _queue_strip.pushSprite(panel, 0, band_top);
        }
    }
    else
    {
        // Fallback without the compose strip: draw straight onto the panel.
        panel->fillRect(0, QUEUE_BAND_TOP, 240, QUEUE_STRIP_HEIGHT * QUEUE_STRIP_COUNT,
                        _theme_color);
        for (int index = first; index <= last; ++index)
        {
            const float delta = static_cast<float>(index) - _queue_scroll_pos;
            const int row_center_y = SCREEN_CENTER + static_cast<int>(delta * QUEUE_ROW_STRIDE);
            draw_row(panel, 0, queue.items[index], row_center_y, std::fabs(delta));
        }
    }

    panel->fillRect(0, QUEUE_BAND_TOP + QUEUE_STRIP_HEIGHT * QUEUE_STRIP_COUNT, 240,
                    240 - QUEUE_BAND_TOP - QUEUE_STRIP_HEIGHT * QUEUE_STRIP_COUNT,
                    _theme_color);
    if (!message.empty())
    {
        panel->setFont(GUI_FONT_CN_SMALL);
        panel->setTextSize(1.0f);
        panel->setTextColor(TFT_RED);
        panel->drawCenterString(compact_label(panel, message, 210).c_str(),
                                SCREEN_CENTER, 214);
    }
}

void GUI_Sonos::renderPlaying(const std::string& /*title*/, const std::string& /*artist*/,
                              bool hasAlbumArt, bool /*isPlaying*/, int /*volumePercent*/)
{
    // The canvas stays the pristine source layer for region restoration.
    if (!hasAlbumArt)
    {
        _canvas->fillScreen(_theme_color);
    }
}

void GUI_Sonos::_restoreCanvasRegion(int x, int y, int width, int height)
{
    if (_restore_buffer == nullptr || width <= 0 || height <= 0 ||
        width > SCREEN_SIZE || width * height > _restore_pixels)
    {
        return;
    }

    const auto* source = static_cast<const uint16_t*>(_canvas->getBuffer());
    for (int row = 0; row < height; ++row)
    {
        std::copy_n(source + (y + row) * SCREEN_SIZE + x, width,
                    _restore_buffer + row * width);
    }
    _canvas->getParent()->pushImage(x, y, width, height, _restore_buffer);
}

void GUI_Sonos::_drawProgressRing(lgfx::v1::LGFXBase* canvas, float positionSeconds,
                                  float durationSeconds, bool reset)
{
    if (durationSeconds <= 0.0f)
    {
        _last_progress_ratio = -1.0f;
        _last_progress_duration = 0.0f;
        return;
    }

    const float ratio = std::max(0.0f, std::min(1.0f, positionSeconds / durationSeconds));
    constexpr int ring_inner_radius = 117;
    constexpr int ring_outer_radius = 120;
    constexpr float ring_start_angle = -90.0f;
    const bool redraw_base = reset || _last_progress_ratio < 0.0f ||
                             std::fabs(_last_progress_duration - durationSeconds) > 0.01f ||
                             ratio < _last_progress_ratio;

    if (redraw_base)
    {
        canvas->fillArc(SCREEN_CENTER, SCREEN_CENTER, ring_inner_radius, ring_outer_radius,
                        ring_start_angle, ring_start_angle + 360.0f, 0x5AEB);
        if (ratio > 0.0f)
        {
            canvas->fillArc(SCREEN_CENTER, SCREEN_CENTER, ring_inner_radius, ring_outer_radius,
                            ring_start_angle, ring_start_angle + ratio * 360.0f, TFT_WHITE);
        }
    }
    else if (ratio > _last_progress_ratio)
    {
        canvas->fillArc(SCREEN_CENTER, SCREEN_CENTER, ring_inner_radius, ring_outer_radius,
                        ring_start_angle + _last_progress_ratio * 360.0f,
                        ring_start_angle + ratio * 360.0f, TFT_WHITE);
    }

    _last_progress_ratio = ratio;
    _last_progress_duration = durationSeconds;
}

void GUI_Sonos::renderPlayingWithOverlay(const std::string& title, const std::string& artist,
                                         bool hasAlbumArt, bool isPlaying, int volumePercent,
                                         float positionSeconds, float durationSeconds,
                                         bool showControls, bool showVolume,
                                         int titleMarqueeOffset, bool muted,
                                         bool externalInput)
{
    renderPlaying(title, artist, hasAlbumArt, isPlaying, volumePercent);
    _canvas->pushSprite(0, 0);
    auto* display = _canvas->getParent();
    draw_metadata(display, title, artist, titleMarqueeOffset);
    _drawProgressRing(display, positionSeconds, durationSeconds, true);
    draw_dynamic_overlays(display, volumePercent, isPlaying, showControls, showVolume,
                          _activePageLabel(), true, muted, externalInput);
    _controls_were_drawn = showControls;
    _last_button_is_playing = isPlaying;
    _last_volume_percent = volumePercent;
    _last_status_kind = status_kind(showVolume, muted, externalInput);
}

void GUI_Sonos::renderBottomOverlay(int volumePercent, bool isPlaying,
                                    float positionSeconds, float durationSeconds,
                                    bool showControls, bool showVolume, bool muted,
                                    bool externalInput)
{
    const int kind = status_kind(showVolume, muted, externalInput);
    const bool refresh_controls = showControls != _controls_were_drawn ||
                                  (showControls && isPlaying != _last_button_is_playing);
    // The status line also has to repaint when the mute state flips on its own
    // (e.g. muted from the Music Assistant UI), not just on volume ticks.
    const bool refresh_status = kind != _last_status_kind ||
                                (showVolume && volumePercent != _last_volume_percent);
    if (refresh_controls)
    {
        for (int i = 0; i < 3; ++i)
        {
            _restoreCanvasRegion(BUTTON_REGION_X[i], BUTTON_REGION_Y,
                                 BUTTON_REGION_SIZE, BUTTON_REGION_SIZE);
        }
    }
    if (refresh_status)
    {
        _restoreCanvasRegion(VOLUME_REGION_X, VOLUME_REGION_Y,
                             VOLUME_REGION_WIDTH, VOLUME_REGION_HEIGHT);
    }

    auto* display = _canvas->getParent();
    _drawProgressRing(display, positionSeconds, durationSeconds, false);
    if (refresh_controls || refresh_status)
    {
        // The status region was just restored to the cover, so whatever
        // belongs there now has to be painted back.
        draw_dynamic_overlays(display, volumePercent, isPlaying,
                              showControls && refresh_controls, showVolume && refresh_status,
                              _activePageLabel(), refresh_status, muted, externalInput);
    }
    _controls_were_drawn = showControls;
    _last_button_is_playing = isPlaying;
    _last_volume_percent = volumePercent;
    _last_status_kind = kind;
}

bool GUI_Sonos::titleNeedsMarquee(const std::string& title)
{
    return title_needs_marquee(_canvas, title);
}

void GUI_Sonos::renderTitleMarquee(const std::string& title, int offsetPx)
{
    if (!_marquee_sprite_ready)
    {
        _restoreCanvasRegion(TITLE_X, TITLE_Y - 3, TITLE_WIDTH, TITLE_HEIGHT);
        draw_title_line(_canvas->getParent(), title, offsetPx);
        return;
    }

    const auto* source = static_cast<const uint16_t*>(_canvas->getBuffer());
    auto* destination = static_cast<uint16_t*>(_marquee_sprite.getBuffer());
    for (int row = 0; row < MARQUEE_HEIGHT; ++row)
    {
        std::copy_n(source + (TITLE_Y - 3 + row) * SCREEN_SIZE + TITLE_X,
                    TITLE_WIDTH, destination + row * TITLE_WIDTH);
    }

    const std::string raw_title = display_title(title);
    constexpr const char* gap = "     ";
    _marquee_sprite.setTextColor(TFT_WHITE);
    _marquee_sprite.setFont(GUI_FONT_CN_BIG);
    _marquee_sprite.setTextSize(1.0f);
    const int cycle_width = _marquee_sprite.textWidth(raw_title.c_str()) +
                            _marquee_sprite.textWidth(gap);
    _marquee_sprite.setClipRect(0, 0, TITLE_WIDTH, TITLE_HEIGHT);
    _marquee_sprite.drawString((raw_title + gap + raw_title).c_str(),
                               -(offsetPx % cycle_width), 3);
    _marquee_sprite.clearClipRect();
    _marquee_sprite.pushSprite(_canvas->getParent(), TITLE_X, TITLE_Y - 3);
}

void GUI_Sonos::renderLyrics(const std::string& title, const std::string& previousLine,
                             const std::string& currentLine, const std::string& nextLine,
                             LYRICS::State lyricsState, int volumePercent, bool showVolume,
                             bool muted, bool externalInput, float positionSeconds,
                             float durationSeconds)
{
    auto* panel = _canvas->getParent();
    panel->fillScreen(_theme_color);
    panel->setTextSize(1.0f);

    // Context header in the same slot the queue uses for its position
    // readout; compacted hardest because the chord is narrowest up there.
    panel->setFont(GUI_FONT_CN_SMALL);
    if (!title.empty())
    {
        panel->setTextColor(0x7BEF);
        panel->drawCenterString(compact_label(panel, title, LYRICS_TITLE_WIDTH).c_str(),
                                SCREEN_CENTER, 14);
    }

    // Full-frame context: base ring + whole elapsed arc. The incremental
    // append path (renderLyricsRing) continues from here between renders.
    _drawProgressRing(panel, positionSeconds, durationSeconds, true);

    if (lyricsState != LYRICS::State::READY)
    {
        panel->setFont(GUI_FONT_CN_SMALL);
        panel->setTextColor(0xBDF7);
        panel->drawCenterString(lyricsState == LYRICS::State::NONE ? "NO LYRICS"
                                                                   : "LOADING LYRICS...",
                                SCREEN_CENTER, SCREEN_CENTER - 6);
    }
    else
    {
        panel->setFont(GUI_FONT_CN_SMALL);
        if (!previousLine.empty())
        {
            panel->setTextColor(0x7BEF);
            panel->drawCenterString(
                compact_label(panel, previousLine, LYRICS_SIDE_WIDTH).c_str(),
                SCREEN_CENTER, LYRICS_PREV_Y);
        }
        if (!nextLine.empty())
        {
            panel->setTextColor(0x7BEF);
            panel->drawCenterString(compact_label(panel, nextLine, LYRICS_SIDE_WIDTH).c_str(),
                                    SCREEN_CENTER, LYRICS_NEXT_Y);
        }

        // Instrumental gaps come through as empty timed lines: show the
        // surrounding lines but leave the centre blank instead of pinning
        // the previous line in the current slot.
        std::string current_first;
        std::string current_second;
        wrap_two_lines(panel, currentLine, LYRICS_CUR_WIDTH, current_first,
                       current_second);
        if (!current_first.empty())
        {
            panel->setFont(GUI_FONT_CN_BIG);
            panel->setTextColor(TFT_WHITE);
            if (current_second.empty())
            {
                panel->drawCenterString(current_first.c_str(), SCREEN_CENTER,
                                        LYRICS_CUR_Y_SINGLE);
            }
            else
            {
                panel->drawCenterString(current_first.c_str(), SCREEN_CENTER,
                                        LYRICS_CUR_Y_TOP);
                panel->drawCenterString(current_second.c_str(), SCREEN_CENTER,
                                        LYRICS_CUR_Y_BOTTOM);
            }
        }
    }

    // Bottom line keeps the player view's semantics (page name / VOL / MUTED
    // / TV INPUT); the playback buttons never appear here - tapping returns
    // to the player instead.
    draw_dynamic_overlays(panel, volumePercent, false, false, showVolume,
                          _activePageLabel(), true, muted, externalInput);
}

void GUI_Sonos::renderLyricsRing(float positionSeconds, float durationSeconds)
{
    _drawProgressRing(_canvas->getParent(), positionSeconds, durationSeconds, false);
}
