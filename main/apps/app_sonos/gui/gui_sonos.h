/**
 * @brief Low-flicker Sonos playback renderer. Networking and media state stay
 * in AppSonos; this class only composes the cover canvas and small overlays.
 */
#pragma once

#include "../../utilities/gui_base/gui_base.h"
#include "../../utilities/ha_client/ha_client.h"
#include <array>
#include <string>

class GUI_Sonos : public GUI_Base
{
    public:
        void init() override;
        /** Speaker page names; the active one is shown on the bottom line. */
        void setTabs(const std::string& left, const std::string& right, int activeIndex);
        void renderStatus(const std::string& line1, const std::string& line2);
        void renderQueueLoading();
        void renderQueue(const HA_CLIENT::MusicAssistantQueueResult& queue, int selectedIndex,
                         const std::string& message = {});
        void renderQueueError(const std::string& message);

        void renderPlaying(const std::string& title, const std::string& artist,
                           bool hasAlbumArt, bool isPlaying, int volumePercent);
        void renderPlayingWithOverlay(const std::string& title, const std::string& artist,
                                      bool hasAlbumArt, bool isPlaying, int volumePercent,
                                      float positionSeconds, float durationSeconds,
                                      bool showControls, bool showVolume,
                                      int titleMarqueeOffset, bool muted,
                                      bool externalInput);
        void renderBottomOverlay(int volumePercent, bool isPlaying,
                                 float positionSeconds, float durationSeconds,
                                 bool showControls, bool showVolume, bool muted,
                                 bool externalInput);

        bool titleNeedsMarquee(const std::string& title);
        void renderTitleMarquee(const std::string& title, int offsetPx);

        /** Snap the queue list animation to an item without flying in. */
        void resetQueueScroll(int selectedIndex);
        /** True once the center-fixed list has stopped easing. */
        bool queueScrollSettled() const;

    private:
        static constexpr int SCREEN_SIZE = 240;
        static constexpr int RESTORE_BUFFER_PIXELS = SCREEN_SIZE * 27;
        static constexpr int MARQUEE_WIDTH = 170;
        static constexpr int MARQUEE_HEIGHT = 30;

        /* Member (heap, inside the app object): it lives only while the player
           is open, so the launcher and the TLS apps keep their heap. It is
           12.9 KB, which is why the app object must stay otherwise small -
           see the static cover staging buffer in album_art_stream.h. */
        std::array<uint16_t, RESTORE_BUFFER_PIXELS> _restore_buffer{};
        LGFX_Sprite _marquee_sprite;
        bool _marquee_sprite_ready = false;
        bool _controls_were_drawn = false;
        /* Which line the bottom status area currently shows: page name,
           volume percentage, or MUTED. Drives the region restore. */
        int _last_status_kind = -1;
        bool _last_button_is_playing = false;
        int _last_volume_percent = -1;
        std::string _tab_left;
        std::string _tab_right;
        int _active_tab = 0;
        float _last_progress_ratio = -1.0f;
        float _last_progress_duration = 0.0f;
        float _queue_scroll_pos = 0.0f;
        int _queue_scroll_target = 0;
        // Flicker-free queue frames are composed in 240x27 strips that
        // reuse the existing restore buffer: zero extra allocation, which
        // matters because CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS=y turns
        // any failed heap request into a reboot.
        LGFX_Sprite _queue_strip;
        bool _queue_strip_ready = false;
        static constexpr int QUEUE_BAND_TOP = 30;
        static constexpr int QUEUE_STRIP_HEIGHT = 27;
        static constexpr int QUEUE_STRIP_COUNT = 7;

        void _restoreCanvasRegion(int x, int y, int width, int height);
        const std::string& _activePageLabel() const;
        void _drawProgressRing(lgfx::v1::LGFXBase* canvas, float positionSeconds,
                               float durationSeconds, bool reset);
};
