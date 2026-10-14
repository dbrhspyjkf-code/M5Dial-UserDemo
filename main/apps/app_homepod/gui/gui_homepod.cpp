/**
 * @file gui_homepod.cpp
 */
#include "gui_homepod.h"
#include <algorithm>
#include <cmath>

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
    constexpr int BUTTON_Y = 120;
    constexpr int BUTTON_REGION_Y = 100;
    constexpr int BUTTON_REGION_SIZE = 40;
    constexpr int BUTTON_REGION_X[3] = {40, 100, 160};
    constexpr uint16_t BUTTON_GLYPH = 0x0000;

    std::string compact_label(lgfx::v1::LGFXBase* canvas, const std::string& text, int max_width)
    {
        if (text.empty() || canvas->textWidth(text.c_str()) <= max_width)
        {
            return text;
        }

        std::string result = text;
        const char* suffix = "...";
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


    enum class PlaybackButton { PREVIOUS, PLAY_PAUSE, NEXT };

    void draw_playback_button(lgfx::v1::LGFXBase* canvas, int x, int y,
                              PlaybackButton button, bool is_playing)
    {
        // Compose the white round button over the cover with alpha rather
        // than filling it solid. It is deliberately drawn only once per
        // full frame, so repeated volume ticks never compound the alpha.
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
        const int x = TITLE_X - (offset_px % cycle_width);
        canvas->setClipRect(TITLE_X, TITLE_Y, TITLE_WIDTH, TITLE_HEIGHT);
        canvas->drawString(scrolling_text.c_str(), x, TITLE_Y);
        canvas->clearClipRect();
    }

    void draw_metadata(lgfx::v1::LGFXBase* canvas, const std::string& title,
                       const std::string& artist, int title_marquee_offset)
    {
        draw_title_line(canvas, title, title_marquee_offset);
        canvas->setTextColor(TFT_WHITE);
        canvas->setFont(GUI_FONT_CN_SMALL);
        canvas->setTextSize(1.0f);
        // Do not substitute the connection transport for a singer. If MA
        // genuinely has no performer metadata, leave this line empty rather
        // than displaying the misleading "AirPlay via Home Assistant" label.
        if (!artist.empty())
        {
            const std::string display_artist = compact_label(canvas, artist, TITLE_WIDTH);
            canvas->drawCenterString(display_artist.c_str(), SCREEN_CENTER, ARTIST_Y);
        }
    }

    void draw_dynamic_overlays(lgfx::v1::LGFXBase* canvas, int volume_percent,
                               bool is_playing, bool show_controls, bool show_volume)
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
    }
}

void GUI_HomePod::init()
{
    // Reuse the already-allocated compact transfer buffer for the marquee.
    // A separate 170×30 DMA Sprite leaves too little contiguous DMA heap for
    // LovyanGFX's JPEG decoder after MA opens an HTTPS connection.
    _marquee_sprite.setColorDepth(16);
    _marquee_sprite.setBuffer(_restore_buffer.data(), MARQUEE_WIDTH, MARQUEE_HEIGHT);
    _marquee_sprite_ready = _marquee_sprite.getBuffer() != nullptr;
}

void GUI_HomePod::renderStatus(const std::string& line1, const std::string& line2)
{
    _canvas->fillScreen(_theme_color);

    _canvas->setFont(GUI_FONT_CN_SMALL);
    _canvas->setTextColor(TFT_WHITE);
    _canvas->setTextSize(1);
    std::string primary = compact_label(_canvas, line1, 200);
    std::string secondary = compact_label(_canvas, line2, 200);
    _canvas->drawCenterString(primary.c_str(), SCREEN_CENTER, 105);
    _canvas->drawCenterString(secondary.c_str(), SCREEN_CENTER, 135);
    _canvas->setFont(GUI_FONT_CN_BIG);

    _draw_quit_button();
    _canvas->pushSprite(0, 0);
}

void GUI_HomePod::renderPlaying(const std::string& /*title*/, const std::string& /*artist*/,
                                bool hasAlbumArt, bool /*isPlaying*/, int /*volumePercent*/)
{
    // The sprite is the pristine source layer: cover art plus optional darken
    // overlay only. Metadata and controls are always painted directly to the
    // panel, so a marquee can restore pixels without holding another bitmap.
    if (!hasAlbumArt)
    {
        _canvas->fillScreen(_theme_color);
    }
}

void GUI_HomePod::_restoreCanvasRegion(int x, int y, int width, int height)
{
    // Sprite pixels have a fixed 240px source stride. pushImage() expects a
    // compact source rectangle, so pack rows first instead of passing a raw
    // sub-rectangle pointer (which corrupts subsequent rows and can flash).
    if (width <= 0 || height <= 0 || width > SCREEN_SIZE ||
        width * height > RESTORE_BUFFER_PIXELS)
    {
        return;
    }

    const auto* source = static_cast<const uint16_t*>(_canvas->getBuffer());
    for (int row = 0; row < height; ++row)
    {
        std::copy_n(source + (y + row) * SCREEN_SIZE + x, width,
                    _restore_buffer.data() + row * width);
    }
    _canvas->getParent()->pushImage(x, y, width, height, _restore_buffer.data());
}

void GUI_HomePod::_drawProgressRing(lgfx::v1::LGFXBase* canvas, float positionSeconds,
                                    float durationSeconds, bool reset)
{
    if (durationSeconds <= 0.0f)
    {
        _last_progress_ratio = -1.0f;
        _last_progress_duration = 0.0f;
        return;
    }

    const float ratio = std::max(0.0f, std::min(1.0f, positionSeconds / durationSeconds));
    // Preserve the 3px ring width while carrying its outer edge to the
    // 240px panel boundary (the fillArc clips naturally at the edge).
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

void GUI_HomePod::renderPlayingWithOverlay(const std::string& title, const std::string& artist,
                                           bool hasAlbumArt, bool isPlaying, int volumePercent,
                                           float positionSeconds, float durationSeconds,
                                           bool showControls, bool showVolume,
                                           int titleMarqueeOffset)
{
    renderPlaying(title, artist, hasAlbumArt, isPlaying, volumePercent);
    _canvas->pushSprite(0, 0);
    auto* display = _canvas->getParent();
    draw_metadata(display, title, artist, titleMarqueeOffset);
    _drawProgressRing(display, positionSeconds, durationSeconds, true);
    draw_dynamic_overlays(display, volumePercent, isPlaying, showControls, showVolume);
    _controls_were_drawn = showControls;
    _volume_was_drawn = showVolume;
    _last_button_is_playing = isPlaying;
    _last_volume_percent = volumePercent;
}

void GUI_HomePod::renderBottomOverlay(int volumePercent, bool isPlaying,
                                      float positionSeconds, float durationSeconds,
                                      bool showControls, bool showVolume)
{
    // Hidden overlays no longer cause repeated photo-strip transfers on every
    // progress tick. Restore and repaint only when their state actually changes.
    const bool refresh_controls = showControls != _controls_were_drawn ||
                                  (showControls && isPlaying != _last_button_is_playing);
    const bool refresh_volume = showVolume != _volume_was_drawn ||
                                (showVolume && volumePercent != _last_volume_percent);
    if (refresh_controls)
    {
        for (int i = 0; i < 3; ++i)
        {
            _restoreCanvasRegion(BUTTON_REGION_X[i], BUTTON_REGION_Y,
                                 BUTTON_REGION_SIZE, BUTTON_REGION_SIZE);
        }
    }
    if (refresh_volume)
    {
        _restoreCanvasRegion(VOLUME_REGION_X, VOLUME_REGION_Y,
                             VOLUME_REGION_WIDTH, VOLUME_REGION_HEIGHT);
    }

    auto* display = _canvas->getParent();
    _drawProgressRing(display, positionSeconds, durationSeconds, false);
    if (refresh_controls || refresh_volume)
    {
        draw_dynamic_overlays(display, volumePercent, isPlaying,
                              showControls && refresh_controls, showVolume && refresh_volume);
    }
    _controls_were_drawn = showControls;
    _volume_was_drawn = showVolume;
    _last_button_is_playing = isPlaying;
    _last_volume_percent = volumePercent;
}

bool GUI_HomePod::titleNeedsMarquee(const std::string& title)
{
    return title_needs_marquee(_canvas, title);
}

void GUI_HomePod::renderTitleMarquee(const std::string& title, int offsetPx)
{
    if (!_marquee_sprite_ready)
    {
        // Low-memory fallback: correct but may be more visibly incremental.
        _restoreCanvasRegion(TITLE_X, TITLE_Y - 3, TITLE_WIDTH, TITLE_HEIGHT);
        draw_title_line(_canvas->getParent(), title, offsetPx);
        return;
    }

    // Compose the cover pixels and title off-screen, then push this one small
    // tile. The panel sees one transfer instead of a visible erase-then-draw.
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
