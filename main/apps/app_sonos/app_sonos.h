/**
 * @brief Controls two speakers (Sonos + HomePod) through Home Assistant.
 *
 * Both players share one player page, like the tabs of the ai-passport
 * player app: a double click of the encoder button flips between the SONOS
 * and HOMEPOD pages, the dial changes volume (a vertical swipe works too),
 * a horizontal swipe on the Sonos page opens the Music Assistant queue, and
 * a single click exits the app.
 */
#pragma once

#include "../app.h"
#include "../../hal/hal.h"
#include "../utilities/ha_client/ha_client.h"
#include "../utilities/lyrics/lyrics.h"
#include "gui/gui_sonos.h"
#include "sonos_config.h"
#include <string>

namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace SONOS
        {
            enum class State { CONNECTING, POLLING, ERROR };
            /* LYRICS: full-screen synced lyrics for the current track
               (tapping the title/artist band toggles it). */
            enum class View { NOW_PLAYING, LYRICS, QUEUE_LOADING, QUEUE, QUEUE_ERROR };
            /* One app, two speakers: the dial flips between these pages, like
               the Sonos/HomePod tabs of the ai-passport player. */
            enum class Page { SONOS = 0, HOMEPOD = 1 };
            constexpr int PAGE_COUNT = 2;

            /* Per-page speaker config: both speakers live on the same HA
               instance, so only the entity ids and the queue capability
               differ. */
            struct PageCfg
            {
                const char* label;
                const char* base_url;
                const char* token;
                const char* entity_id;
                const char* alt_entity_id;   /* "" when there is none */
                bool has_queue;
                /* Source name to select when the speaker is stolen by another
                   input (HDMI/TV). "" when that makes no sense for the page. */
                const char* queue_source;
            };

            struct Data_t
            {
                HAL::HAL* hal = nullptr;
                State state = State::CONNECTING;
                View view = View::NOW_PLAYING;
                Page page = Page::HOMEPOD;   /* 默认页 (2026-11-12): play_music 高频出口 */
                std::string error_message;
                std::string queue_message;
                std::string media_state;
                std::string title;
                std::string artist;
                std::string entity_picture;        /* chosen source */
                std::string entity_picture_local;  /* HA proxy fallback */
                std::string art_key;
                std::string media_position_updated_at;
                float media_position = 0.0f;
                float media_duration = 0.0f;
                float volume = 0.5f;
                uint32_t position_received_ms = 0;
                uint32_t last_progress_render_ms = 0;
                uint32_t last_marquee_render_ms = 0;
                int marquee_offset_px = 0;
                uint32_t last_poll_ms = 0;
                uint32_t volume_display_until_ms = 0;
                uint32_t controls_visible_until_ms = 0;
                bool has_album_art = false;
                /* Backoff after a failed cover fetch: without it the app
                   retried every poll, and the blocking decode starved the
                   encoder/touch so the dial looked dead. */
                uint32_t art_retry_after_ms = 0;
                int art_fail_count = 0;
                /* 0 = full rendition, 1 = small rendition, 2 = LAN proxy.
                   One source per poll keeps a bad link from stalling the UI. */
                int art_stage = 0;
                bool controls_visible = false;
                bool alt_source_active = false;
                HA_CLIENT::MusicAssistantQueueResult queue;
                int queue_selected_index = 0;
                uint32_t last_queue_render_ms = 0;
                int poll_fail_count = 0;
                /* 上次 WiFi 强制重连时间 (连续失败自愈的冷却基准) */
                uint32_t last_wifi_heal_ms = 0;
                bool volume_dirty = false;
                /* A muted speaker swallows volume changes, so remember both
                   the state and whether the user is asking for more. */
                bool muted = false;
                bool volume_up_intent = false;
                /* The Arc was taken over by its HDMI input: HA still reports
                   "playing" with media_title "TV Audio", so this must not be
                   rendered as a track (see _reclaim_queue). */
                bool external_input = false;
                uint32_t last_volume_change_ms = 0;
                /* Synced lyrics (view + tick bookkeeping; the line data
                   itself lives in the LYRICS module). */
                int lyrics_index = -1;
                LYRICS::State lyrics_state = LYRICS::State::IDLE;
                uint32_t last_lyrics_check_ms = 0;
            };
        }

        class AppSonos : public APP_BASE
        {
            private:
                const char* _tag = "AppSonos";

                void _refresh_state();
                const SONOS::PageCfg& _page() const;
                void _switch_page(int direction);
                const char* _control_entity_id() const;
                const char* _queue_entity_id() const;
                bool _push_volume();
                bool _reclaim_queue();
                bool _refresh_album_art();
                bool _refresh_album_art_snapshot();
                float _current_position() const;
                void _handle_encoder();
                bool _handle_encoder_button();
                void _handle_touch();
                void _open_queue();
                void _close_queue();
                void _open_lyrics();
                void _close_lyrics();
                void _handle_lyrics();
                void _play_selected_queue_item();
                void _handle_poll();
                void _handle_volume_debounce();
                void _handle_volume_indicator_timeout();
                void _handle_controls_timeout();
                void _handle_title_marquee();
                void _handle_queue_anim();
                void _handle_progress();
                void _render(bool full_frame = true);

            public:
                SONOS::Data_t _data;
                GUI_Sonos _gui;

                GUI_Base* getGui() override { return &_gui; }
                void onSetup();
                void onCreate();
                void onRunning();
                void onDestroy();
        };
    }
}
