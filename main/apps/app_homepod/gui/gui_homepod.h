/**
 * @brief Pure HomePod display renderer. No networking or application state.
 */
#pragma once

#include "../../utilities/gui_base/gui_base.h"
#include <array>
#include <string>

class GUI_HomePod : public GUI_Base
{
    public:
        void init() override;
        void renderStatus(const std::string& line1, const std::string& line2);

        /** Draw playback controls and audio metadata over a full-screen cover. */
        void renderPlaying(const std::string& title, const std::string& artist,
                           bool hasAlbumArt, bool isPlaying, int volumePercent);

        /** Convenience entry: draw metadata + bottom overlay without the
         *  caller having to chain both calls. */
        void renderPlayingWithOverlay(const std::string& title, const std::string& artist,
                                      bool hasAlbumArt, bool isPlaying, int volumePercent,
                                      float positionSeconds, float durationSeconds,
                                      bool showControls, bool showVolume,
                                      int titleMarqueeOffset);

        /** Repaint dynamic edge/control overlays without touching cover art. */
        void renderBottomOverlay(int volumePercent, bool isPlaying,
                                 float positionSeconds, float durationSeconds,
                                 bool showControls, bool showVolume);

        bool titleNeedsMarquee(const std::string& title);
        void renderTitleMarquee(const std::string& title, int offsetPx);

    private:
        static constexpr int SCREEN_SIZE = 240;
        static constexpr int RESTORE_BUFFER_PIXELS = SCREEN_SIZE * 27;
        static constexpr int MARQUEE_WIDTH = 170;
        static constexpr int MARQUEE_HEIGHT = 30;
        std::array<uint16_t, RESTORE_BUFFER_PIXELS> _restore_buffer{};
        LGFX_Sprite _marquee_sprite;
        bool _marquee_sprite_ready = false;
        bool _controls_were_drawn = false;
        bool _volume_was_drawn = false;
        bool _last_button_is_playing = false;
        int _last_volume_percent = -1;
        float _last_progress_ratio = -1.0f;
        float _last_progress_duration = 0.0f;
        void _restoreCanvasRegion(int x, int y, int width, int height);
        void _drawProgressRing(lgfx::v1::LGFXBase* canvas, float positionSeconds,
                               float durationSeconds, bool reset);
};
