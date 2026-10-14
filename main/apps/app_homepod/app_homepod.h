/**
 * @brief Displays HomePod media state and changes volume through Home
 * Assistant's Apple TV integration. AirPlay itself is not decoded here.
 */
#pragma once

#include "../app.h"
#include "../../hal/hal.h"
#include "gui/gui_homepod.h"
#include "homepod_config.h"
#include <string>

namespace MOONCAKE
{
    namespace USER_APP
    {
        namespace HOMEPOD
        {
            enum class State { CONNECTING, POLLING, ERROR };

            struct Data_t
            {
                HAL::HAL* hal = nullptr;
                State state = State::CONNECTING;
                std::string error_message;
                std::string media_state;
                std::string title;
                std::string artist;
                std::string album;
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
                bool direct_source_active = false;
                int poll_fail_count = 0;
                bool volume_dirty = false;
                uint32_t last_volume_change_ms = 0;
            };
        }

        class AppHomePod : public APP_BASE
        {
            private:
                const char* _tag = "AppHomePod";

                void _refresh_state();
                const char* _control_entity_id() const;
                void _handle_encoder();
                void _handle_touch();
                void _handle_poll();
                void _handle_volume_debounce();
                void _handle_volume_indicator_timeout();
                void _handle_controls_timeout();
                void _handle_title_marquee();
                void _handle_progress();
                bool _refresh_album_art();
                bool _refresh_album_art_snapshot();
                float _current_position() const;
                void _render(bool full_frame = true);

            public:
                HOMEPOD::Data_t _data;
                GUI_HomePod _gui;

                GUI_Base* getGui() override { return &_gui; }
                void onSetup();
                void onCreate();
                void onRunning();
                void onDestroy();
        };
    }
}
