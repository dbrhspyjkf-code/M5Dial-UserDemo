/**
 * @brief Low-flicker Sonos playback renderer. Networking and media state stay
 * in AppSonos; this class only composes the cover canvas and small overlays.
 */
#pragma once

#include "../../utilities/gui_base/gui_base.h"
#include "../../utilities/ha_client/ha_client.h"
#include "../../utilities/lyrics/lyrics.h"
#include <array>
#include <string>

class GUI_Sonos : public GUI_Base
{
    public:
        /* Frees the lazily allocated restore buffer (see _restore_buffer). */
        ~GUI_Sonos() override;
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

        /* Full lyrics view (theme background, like the queue views): dim
           context title on top, previous/current/next lyric lines in the
           middle, progress ring and the shared bottom status line. Draws
           only on the panel - the canvas keeps holding the streamed cover
           for the return to the player view. */
        void renderLyrics(const std::string& title, const std::string& previousLine,
                          const std::string& currentLine, const std::string& nextLine,
                          LYRICS::State lyricsState, int volumePercent, bool showVolume,
                          bool muted, bool externalInput, float positionSeconds,
                          float durationSeconds);
        /* Incremental ring append between two full lyrics renders. */
        void renderLyricsRing(float positionSeconds, float durationSeconds);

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

        /* Allocated in init() and freed with the GUI, NOT part of the object:
           keeping 12.9 KB inside AppSonos made `new AppSonos` throw
           bad_alloc on the fragmented heap right after boot, which aborted
           the device on the first entry (2026-10-22). */
        uint16_t* _restore_buffer = nullptr;
        /* Capacity actually allocated (pixels). The full 240x27 tile drives
           both the region restore and the queue strip; if the heap cannot
           give 12.9 KB we fall back to 10.2 KB, which still restores every
           region (the marquee needs 170x30 = 5100 px) but leaves the queue
           list drawing directly on the panel. */
        int _restore_pixels = 0;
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
