/**
 * @brief Controls a Sonos speaker through Home Assistant's REST API.
 *
 * The playing view uses a streamed cover-art canvas plus small incremental
 * overlays; touch reveals prev/play-pause/next, the encoder changes volume,
 * and the encoder button exits the app.
 */
#pragma once

#include "../app.h"
#include "../../hal/hal.h"
#include "../utilities/ha_client/ha_client.h"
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
            enum class View { NOW_PLAYING, QUEUE_LOADING, QUEUE, QUEUE_ERROR };

            struct Data_t
            {
                HAL::HAL* hal = nullptr;
                State state = State::CONNECTING;
                View view = View::NOW_PLAYING;
                std::string error_message;
                std::string queue_message;
                std::string media_state;
                std::string title;
                std::string artist;
                std::string entity_picture;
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
                bool controls_visible = false;
                bool ma_source_active = false;
                HA_CLIENT::MusicAssistantQueueResult queue;
                int queue_selected_index = 0;
                uint32_t last_queue_render_ms = 0;
                int poll_fail_count = 0;
                bool volume_dirty = false;
                uint32_t last_volume_change_ms = 0;
            };
        }

        class AppSonos : public APP_BASE
        {
            private:
                const char* _tag = "AppSonos";

                void _refresh_state();
                const char* _control_entity_id() const;
                bool _refresh_album_art();
                bool _refresh_album_art_snapshot();
                float _current_position() const;
                void _handle_encoder();
                bool _handle_encoder_button();
                void _handle_touch();
                void _open_queue();
                void _close_queue();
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
