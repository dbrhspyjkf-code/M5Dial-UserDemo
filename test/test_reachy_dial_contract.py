import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


class ReachyDialContractTests(unittest.TestCase):
    def test_launcher_replaces_ac_slot_with_reachy(self):
        render = (ROOT / "main/apps/launcher/launcher_render_callback.hpp").read_text()
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        header = (ROOT / "main/apps/launcher/launcher.h").read_text()

        self.assertIn('"REACHY", ""', render)
        self.assertIn("#include \"../app_reachy/app_reachy.h\"", header)
        self.assertIn("case 6:", launcher)
        self.assertIn("new MOONCAKE::USER_APP::AppReachy", launcher)

    def test_reachy_app_fetches_recent_chat_markers(self):
        client = (ROOT / "main/apps/utilities/reachy_client/reachy_client.cpp").read_text()
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()

        self.assertIn("/api/logs?filter=chat&limit=", client)
        for marker in ("xz stt:", "xz tts text:", "qwen stt:", "qwen response:"):
            self.assertIn(marker, client)
        self.assertIn("fetch_recent_turn", app)

    def test_reachy_manager_disables_idle_screen_only_for_reachy(self):
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        self.assertIn("_simple_app_manager(app_ptr, selectedNum == 6)", launcher)
        manager = launcher.split("void Launcher::_simple_app_manager", 1)[1]
        self.assertIn("suppress_idle_screen", manager)
        self.assertIn("if (suppress_idle_screen || !IDLE_SCREEN::tick(_data.hal))", manager)

    def test_reachy_page_layout_keeps_ai_text_clear_of_bottom(self):
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        chat = gui.split("void GUI_Reachy::renderChat", 1)[1].split("void GUI_Reachy::renderAudio", 1)[0]
        self.assertNotIn("drawCenterString(status.c_str()", chat)
        self.assertNotIn("_draw_page_hint", chat)
        self.assertIn('_canvas->drawString("AI", 36, 128);', gui)
        self.assertIn("y = 145;", gui)
        self.assertIn("y += 20;", gui)

    def test_reachy_other_pages_use_chat_body_font(self):
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        self.assertIn("canvas->setFont(GUI_FONT_CN_SMALL);", gui)

        audio = gui.split("void GUI_Reachy::renderAudio", 1)[1].split("void GUI_Reachy::renderSystem", 1)[0]
        system = gui.split("void GUI_Reachy::renderSystem", 1)[1].split("void GUI_Reachy::renderMode", 1)[0]
        self.assertNotIn("setFont(&fonts::Font0);", audio)
        self.assertNotIn("setFont(&fonts::Font0);", system)
        self.assertIn("_draw_row(_canvas, 58", audio)
        self.assertIn("_draw_row(_canvas, 148", audio)
        self.assertIn("_draw_row(_canvas, 58", system)
        self.assertIn("_draw_row(_canvas, 148", system)

    def test_reachy_icon_generated_from_user_image(self):
        icon = (ROOT / "main/apps/launcher/launcher_icons/icon_reachy.h").read_text()
        self.assertIn("Simplified Reachy icon", icon)

    def test_reachy_refreshes_with_low_latency(self):
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        self.assertIn("static const uint32_t POLL_MS = 800;", app)

    def test_reachy_encoder_controls_volume_without_page_switching(self):
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        handler = app.split("void AppReachy::_handle_encoder()", 1)[1].split("void AppReachy::_handle_touch()", 1)[0]
        self.assertIn("if (_data.page == REACHY::CHAT)", handler)
        self.assertIn("_ensure_mic_enabled();", handler)
        self.assertIn("_adjust_volume(direction);", handler)
        self.assertNotIn("_next_page(direction);", handler)
        self.assertIn("void AppReachy::_adjust_volume(int direction)", app)
        self.assertIn("void AppReachy::_ensure_mic_enabled()", app)

    def test_reachy_progress_ring_can_fill_to_100_percent(self):
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        progress = gui.split("static void _draw_edge_progress", 1)[1].split("void GUI_Reachy::renderChat", 1)[0]
        self.assertIn("360 * percent", progress)
        self.assertIn("if (percent >= 100)", progress)

    def test_reachy_has_multi_page_audio_system_mode_controls(self):
        header = (ROOT / "main/apps/app_reachy/app_reachy.h").read_text()
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.h").read_text()
        client = (ROOT / "main/apps/utilities/reachy_client/reachy_client.cpp").read_text()

        for page in ("CHAT", "AUDIO", "MODE", "SYSTEM"):
            self.assertIn(page, header)
        enum_body = header.split("enum Page", 1)[1].split("};", 1)[0]
        self.assertNotIn("VIDEO", enum_body)
        self.assertLess(enum_body.index("CHAT"), enum_body.index("AUDIO"))
        self.assertLess(enum_body.index("AUDIO"), enum_body.index("MODE"))
        self.assertLess(enum_body.index("MODE"), enum_body.index("SYSTEM"))
        self.assertIn("_handle_touch", app)
        self.assertIn("_handle_encoder", app)
        self.assertIn("renderAudio", gui)
        self.assertIn("renderSystem", gui)
        for endpoint in (
            "/api/volume",
            "/api/audio/input",
            "/api/audio/vad",
            "/api/system/restart",
            "/api/system/power",
        ):
            self.assertIn(endpoint, client)
        self.assertIn("HTTP_METHOD_PUT", client)
        self.assertIn("HTTP_METHOD_POST", client)

    def test_reachy_shutdown_uses_poweroff_api_after_confirmation(self):
        header = (ROOT / "main/apps/app_reachy/app_reachy.h").read_text()
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_reachy/gui/gui_reachy.h").read_text()
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        client_h = (ROOT / "main/apps/utilities/reachy_client/reachy_client.h").read_text()
        client = (ROOT / "main/apps/utilities/reachy_client/reachy_client.cpp").read_text()

        self.assertIn("shutdown_confirm", header)
        self.assertIn("power_off_reachy", client_h)
        self.assertIn('"{\\\"action\\\":\\\"poweroff\\\"}"', client)
        self.assertIn("void AppReachy::_shutdown_reachy()", app)
        self.assertIn("_data.shutdown_confirm = true", app)
        self.assertNotIn("shutdown locked", app)
        self.assertIn("bool shutdown_confirm", gui_h)
        self.assertIn("Shutdown Reachy?", gui)

    def test_reachy_mode_page_controls_backend_voice_and_restart_confirm(self):
        header = (ROOT / "main/apps/app_reachy/app_reachy.h").read_text()
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_reachy/gui/gui_reachy.h").read_text()
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        client_h = (ROOT / "main/apps/utilities/reachy_client/reachy_client.h").read_text()
        client = (ROOT / "main/apps/utilities/reachy_client/reachy_client.cpp").read_text()

        self.assertIn("struct ModeState", client_h)
        self.assertIn("fetch_mode_state", client_h)
        self.assertIn("set_backend", client_h)
        self.assertIn("set_voice", client_h)
        self.assertIn("/api/conversation/backend", client)
        self.assertIn("/api/conversation/voice", client)
        self.assertIn('\\"backend\\"', client)
        self.assertIn('\\"voice\\"', client)

        self.assertIn("MODE_EDIT_BACKEND", header)
        self.assertIn("MODE_EDIT_VOICE", header)
        self.assertIn("restart_confirm", header)
        self.assertIn("renderMode", gui_h)
        self.assertIn("renderMode", gui)
        self.assertIn("QWEN", gui)
        self.assertIn("XIAOZHI", gui)
        self.assertIn("Disable", gui)
        self.assertIn("Restart now?", gui)
        self.assertIn("_fetch_mode", app)
        self.assertIn("_apply_mode", app)
        self.assertIn("set_backend", app)
        self.assertIn("set_voice", app)
        self.assertIn("restart_yrobot", app)
        self.assertIn("_cycle_voice", app)

    def test_launcher_defaults_to_reachy_after_first_menu_update(self):
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        simple_menu = (ROOT / "main/apps/utilities/smooth_menu/src/simple_menu/simple_menu.cpp").read_text()

        self.assertIn("DEFAULT_SELECTED_APP = 6", launcher)
        self.assertIn("_data.menu->goToItem(DEFAULT_SELECTED_APP)", launcher)
        self.assertNotIn("_selector->goToItem(0);", simple_menu)

    def test_sonos_app_uses_pod_style_playback_overlay(self):
        app_h = (ROOT / "main/apps/app_sonos/app_sonos.h").read_text()
        app = (ROOT / "main/apps/app_sonos/app_sonos.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_sonos/gui/gui_sonos.h").read_text()
        gui = (ROOT / "main/apps/app_sonos/gui/gui_sonos.cpp").read_text()
        stream_h = ROOT / "main/apps/utilities/album_art_stream/album_art_stream.h"

        self.assertTrue(stream_h.exists())
        self.assertIn('album_art_stream/album_art_stream.h', app)
        # The cover fetch + JPEG decode must run on core 1: core 0 has no
        # free interrupt slots (ir_bridge RMT), and its first TLS RSA op
        # aborted+rebooted the device on Sonos entry (2026-10-17).
        self.assertIn("ALBUM_ART::draw_via_app_cpu", app)
        stream = stream_h.read_text()
        self.assertIn("drawJpg", stream)
        self.assertIn("xTaskCreatePinnedToCore", stream)
        self.assertIn("ART_APP_CPU = 1", stream)
        self.assertIn("entity_picture", app_h)
        self.assertIn("media_duration", app_h)
        self.assertIn("media_position_updated_at", app_h)
        self.assertIn("PROGRESS_REFRESH_MS = 500", app)
        self.assertIn("MARQUEE_REFRESH_MS = 250", app)
        self.assertIn("VOLUME_DISPLAY_MS = 1200", app)
        self.assertIn("CONTROLS_DISPLAY_MS = 3000", app)
        self.assertIn("_refresh_album_art_snapshot", app)
        self.assertIn("_handle_title_marquee", app)
        self.assertIn("_handle_progress", app)
        self.assertIn("controls_visible", app_h)
        self.assertIn("renderPlayingWithOverlay", gui_h)
        self.assertIn("renderBottomOverlay", gui_h)
        self.assertIn("renderTitleMarquee", gui_h)
        self.assertIn("RESTORE_BUFFER_PIXELS = SCREEN_SIZE * 27", gui_h)
        self.assertIn("fillArc", gui)
        self.assertIn("ring_inner_radius = 117", gui)
        self.assertIn("ring_outer_radius = 120", gui)
        self.assertIn("pushSprite(_canvas->getParent(), TITLE_X", gui)
        self.assertIn("VOLUME_REGION_X = 80", gui)
        self.assertIn("VOLUME_REGION_WIDTH = 80", gui)
        self.assertIn("_restoreCanvasRegion(VOLUME_REGION_X, VOLUME_REGION_Y", gui)
        self.assertNotIn("_restoreCanvasRegion(0, VOLUME_REGION_Y, SCREEN_SIZE", gui)
        self.assertNotIn("pushRotateZoom", gui)
        self.assertNotIn("AirPlay via Home Assistant", gui)

    def test_sonos_queue_browser_uses_music_assistant_queue_actions(self):
        app_h = (ROOT / "main/apps/app_sonos/app_sonos.h").read_text()
        app = (ROOT / "main/apps/app_sonos/app_sonos.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_sonos/gui/gui_sonos.h").read_text()
        gui = (ROOT / "main/apps/app_sonos/gui/gui_sonos.cpp").read_text()
        config = (ROOT / "main/apps/app_sonos/sonos_config.example.h").read_text()
        client_h = (ROOT / "main/apps/utilities/ha_client/ha_client.h").read_text()
        client = (ROOT / "main/apps/utilities/ha_client/ha_client.cpp").read_text()

        self.assertIn("MusicAssistantQueueItem", client_h)
        self.assertIn("MusicAssistantQueueResult", client_h)
        self.assertIn("get_music_assistant_queue", client_h)
        self.assertIn("get_music_assistant_queue_items", client_h)
        self.assertIn("player_queues/items", client)
        self.assertIn("player_queues/play_index", client)
        self.assertIn("play_music_assistant_index", client_h)
        self.assertIn("MusicAssistantQueueResult& result", client_h)
        self.assertIn("play_music_assistant_item", client_h)
        self.assertIn("music_assistant/get_queue?return_response", client)
        self.assertIn("music_assistant/play_media", client)
        self.assertIn("media_id", client)
        self.assertIn("enqueue", client)
        self.assertNotIn("sonos/get_queue?return_response", client)
        self.assertNotIn("sonos/play_queue", client)
        self.assertIn("SONOS_MA_ENTITY_ID", config)
        self.assertIn("SONOS_MA_API_URL", config)
        self.assertIn("SONOS_MA_API_TOKEN", config)
        self.assertIn("SONOS_MA_ENTITY_ID", app)
        self.assertIn("_control_entity_id", app)
        self.assertIn("ma_source_active", app_h)
        self.assertIn("SONOS_MA_API_URL", app)
        self.assertIn("SONOS_MA_API_TOKEN", app)
        self.assertIn("SET MA TOKEN", app)
        self.assertIn("enum class View", app_h)
        self.assertIn("QUEUE_LOADING", app_h)
        self.assertIn("QUEUE_ERROR", app_h)
        self.assertIn("_open_queue", app)
        self.assertIn("_play_selected_queue_item", app)
        self.assertIn("SWIPE_DISTANCE", app)
        self.assertIn("renderQueueLoading", gui_h)
        self.assertIn("renderQueue", gui_h)
        self.assertIn("renderQueueError", gui_h)
        self.assertIn("QUEUE_SIDE_ROWS = 2", gui)
        self.assertIn("QUEUE_ROW_STRIDE", gui)
        self.assertIn("GUI_FONT_CN_BIG", gui)
        self.assertIn("resetQueueScroll", gui_h)
        self.assertIn("queueScrollSettled", gui_h)
        self.assertIn("resetQueueScroll", app)
        self.assertIn("_handle_queue_anim", app)
        # Queue views must draw directly on the panel; painting them on the
        # canvas sprite destroyed the streamed cover and leaked list pixels
        # into the player page (2026-08-28).
        self.assertIn("auto* panel = _canvas->getParent()", gui)
        self.assertIn("QUEUE_STRIP_HEIGHT", gui)
        self.assertIn("_queue_strip", gui_h)
        self.assertNotIn("_canvas->pushSprite(0, 0);\n}\n\nvoid GUI_Sonos::renderPlaying", gui)
        self.assertNotIn("pushRotateZoom", gui)
        # Regression guards: whole-struct temporaries of Data_t or the
        # ~5.6 KB queue snapshot overflowed the 8 KB main task stack and
        # restarted the device on Sonos entry (2026-08-28).
        self.assertIn("_data.queue.clear()", app)
        self.assertIn("items.fill(MusicAssistantQueueItem{})", client_h)
        self.assertNotIn("= SONOS::Data_t{}", app)
        self.assertNotIn("MusicAssistantQueueResult{}", app)

    def test_homepod_app_reads_media_state_and_debounces_volume_updates(self):
        app_h = (ROOT / "main/apps/app_homepod/app_homepod.h").read_text()
        app = (ROOT / "main/apps/app_homepod/app_homepod.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_homepod/gui/gui_homepod.h").read_text()
        gui = (ROOT / "main/apps/app_homepod/gui/gui_homepod.cpp").read_text()
        config = (ROOT / "main/apps/app_homepod/homepod_config.example.h").read_text()
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        launcher_h = (ROOT / "main/apps/launcher/launcher.h").read_text()
        render = (ROOT / "main/apps/launcher/launcher_render_callback.hpp").read_text()
        ignored = (ROOT / ".gitignore").read_text()

        self.assertIn("HOMEPOD_ENTITY_ID", config)
        self.assertIn("HOMEPOD_DIRECT_ENTITY_ID", config)
        self.assertIn("HOMEPOD_DIRECT_ENTITY_ID", app)
        self.assertIn("_control_entity_id", app)
        self.assertIn("direct_source_active", app_h)
        self.assertIn("homepod_config.h", ignored)
        self.assertIn("CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384", (ROOT / "sdkconfig.defaults").read_text())
        self.assertIn("CONFIG_MBEDTLS_DYNAMIC_BUFFER=y", (ROOT / "sdkconfig.defaults").read_text())
        self.assertIn("CONFIG_MBEDTLS_DYNAMIC_FREE_CONFIG_DATA=y", (ROOT / "sdkconfig.defaults").read_text())
        self.assertIn("HA_CLIENT::get_state", app)
        self.assertIn("HA_CLIENT::set_volume", app)
        self.assertIn("your_music_assistant_player", config)
        self.assertNotIn('"homeassistant", "update_entity"', app)
        self.assertIn("POLL_MS = 3000", app)
        self.assertIn("VOLUME_DEBOUNCE_MS = 400", app)
        self.assertIn("VOLUME_STEP = 0.05f", app)
        self.assertIn("HOME ASSISTANT OFFLINE", app)
        self.assertIn("VOLUME UPDATE FAILED", app)
        self.assertIn("renderPlaying", gui_h)
        self.assertIn("media_album_artist", (ROOT / "main/apps/utilities/ha_client/ha_client.cpp").read_text())
        self.assertIn("is_airplay_source_label", app)
        self.assertIn("media.album_artist", app)
        self.assertIn("performer_from(media)", app)
        self.assertNotIn("HOMEPOD_RECEIVER_METADATA_ENTITY_ID", app)
        self.assertNotIn('artist.empty() ? "AirPlay via Home Assistant"', gui)
        self.assertIn("setTextSize(1.0f)", gui)
        self.assertNotIn("TURN DIAL TO ADJUST", gui)
        self.assertIn('album_art_stream/album_art_stream.h', app)
        # Same core-1 requirement as Sonos: a core-0 TLS fetch aborts.
        self.assertIn("ALBUM_ART::draw_via_app_cpu", app)
        self.assertIn("esp_crt_bundle_attach", (ROOT / "main/apps/utilities/album_art_stream/album_art_stream.h").read_text())
        self.assertIn("_refresh_album_art_snapshot", app)
        self.assertIn("media changed while artwork was loading", app)
        self.assertIn("config.timeout_ms = 5000", (ROOT / "main/apps/utilities/album_art_stream/album_art_stream.h").read_text())
        self.assertIn("WIFI_CONNECT::connect(HOMEPOD_WIFI_SSID, HOMEPOD_WIFI_PASSWORD, 4000)", app)
        self.assertIn("Show metadata immediately after HA state arrives", app)
        self.assertIn("drawJpg", (ROOT / "main/apps/utilities/album_art_stream/album_art_stream.h").read_text())
        self.assertIn("entity_picture", app_h)
        self.assertIn("Music Assistant can rotate signed URLs", app)
        self.assertIn("A new title is the reliable track boundary", app)
        self.assertIn("media_duration", app_h)
        self.assertIn("PROGRESS_REFRESH_MS = 500", app)
        self.assertIn("MARQUEE_REFRESH_MS = 250", app)
        self.assertIn("_handle_title_marquee", app)
        self.assertIn("marquee_offset_px", app_h)
        self.assertNotIn("ROTATION_REFRESH_MS", app)
        self.assertNotIn("_handle_artwork_rotation", app)
        self.assertNotIn("artwork_rotation_degrees", app_h)
        self.assertIn("VOLUME_DISPLAY_MS = 1200", app)
        self.assertIn("CONTROLS_DISPLAY_MS = 3000", app)
        self.assertIn("volume_display_until_ms", app_h)
        self.assertIn("controls_visible_until_ms", app_h)
        self.assertIn("_handle_controls_timeout", app)
        self.assertIn("controls_visible", app_h)
        self.assertIn("renderBottomOverlay", gui_h)
        self.assertIn("showControls", gui_h)
        self.assertIn("showVolume", gui_h)
        self.assertIn("fillArc", gui)
        self.assertIn("ring_inner_radius = 117", gui)
        self.assertIn("ring_outer_radius = 120", gui)
        self.assertIn("ratio > _last_progress_ratio", gui)
        self.assertIn("Hidden overlays no longer cause repeated photo-strip transfers", gui)
        self.assertIn("refresh_controls", gui)
        self.assertIn("refresh_volume", gui)
        self.assertNotIn("renderRotatingPlaying", gui_h)
        self.assertNotIn("renderRotationAccent", gui_h)
        self.assertNotIn("draw_cd_rotation_accent", gui)
        self.assertNotIn("pushRotateZoom", gui)
        self.assertIn("media_position_updated_at", app)
        self.assertNotIn("last_entity_refresh_ms", app_h)
        self.assertIn("parse_ha_utc_timestamp", app)
        self.assertNotIn('"PLAYING"', gui)
        self.assertIn("media_previous_track", app)
        self.assertIn("media_play_pause", app)
        self.assertIn("media_next_track", app)
        self.assertIn("PlaybackButton::PREVIOUS", gui)
        self.assertIn("PlaybackButton::NEXT", gui)
        self.assertNotIn('drawCenterString("HOME POD"', gui)
        self.assertIn("VOL %d%%", gui)
        self.assertIn("y >= 98 && y <= 142", app)
        self.assertIn("x >= 38 && x <= 82", app)
        self.assertIn("x >= 158 && x <= 202", app)
        self.assertIn("A hidden control layer consumes its first tap", app)
        self.assertIn("_handle_volume_indicator_timeout", app)
        self.assertIn("titleNeedsMarquee", gui_h)
        self.assertIn("renderTitleMarquee", gui_h)
        self.assertIn("_restoreCanvasRegion", gui_h)
        self.assertIn("getBuffer", gui)
        self.assertIn("RESTORE_BUFFER_PIXELS = SCREEN_SIZE * 27", gui_h)
        self.assertIn("MARQUEE_WIDTH = 170", gui_h)
        self.assertIn("_marquee_sprite", gui_h)
        self.assertIn("setBuffer(_restore_buffer.data()", gui)
        self.assertIn("Reuse the already-allocated compact transfer buffer", gui)
        self.assertNotIn("createSprite", gui)
        self.assertIn("std::copy_n", gui)
        self.assertIn("fixed 240px source stride", gui)
        self.assertIn("setClipRect", gui)
        self.assertIn("pushSprite(_canvas->getParent(), TITLE_X", gui)
        self.assertIn("clearClipRect", gui)
        self.assertNotIn("_button_background", gui)
        self.assertNotIn("_volume_background", gui)
        self.assertNotIn("fillRectAlpha(bar_x", gui)
        self.assertNotIn("VOLUME_ROW_Y", gui_h)
        self.assertNotIn("PROGRESS_ROW_Y", gui)
        self.assertIn("_canvas->setFont(GUI_FONT_CN_SMALL);", gui)
        self.assertIn("canvas->setTextSize(1.0f);", gui)
        self.assertIn("BUTTON_Y = 120", gui)
        self.assertIn("TITLE_X = 35", gui)
        self.assertIn("TITLE_WIDTH = 170", gui)
        self.assertIn("TITLE_Y = 151", gui)
        self.assertIn("ARTIST_Y = 180", gui)
        self.assertIn("VOLUME_Y = 207", gui)
        self.assertIn("VOLUME_REGION_X = 80", gui)
        self.assertIn("VOLUME_REGION_WIDTH = 80", gui)
        self.assertIn("_restoreCanvasRegion(VOLUME_REGION_X, VOLUME_REGION_Y", gui)
        self.assertNotIn("_restoreCanvasRegion(0, VOLUME_REGION_Y, SCREEN_SIZE", gui)
        self.assertIn("PROGRESS_REFRESH_MS", app)
        self.assertIn("_handle_progress();", app)
        self.assertIn("_handle_title_marquee();", app)
        self.assertIn("raw_title + gap + raw_title", gui)
        self.assertIn("cycle_width", gui)
        self.assertNotIn("split_two_line_label", gui)
        self.assertIn("#include \"../app_homepod/app_homepod.h\"", launcher_h)
        self.assertIn("case 10:", launcher)
        self.assertIn("new MOONCAKE::USER_APP::AppHomePod", launcher)
        self.assertIn("ICON_NUM                    11", render)
        self.assertIn("\"HOME\", \"POD\"", render)
        self.assertIn("image_data_icon_homepod", render)
        self.assertIn("drawCenterString(\"POD\"", render)
        self.assertIn("y - (is_selected ? 9 : 8)", render)
        self.assertNotIn("_draw_top_icon", gui)
        self.assertIn("static_cast<int>(icon_list.size())", launcher)
        self.assertIn("DEFAULT_SELECTED_APP = 6", launcher)
        self.assertIn("State { CONNECTING, POLLING, ERROR }", app_h)

    def test_reachy_video_page_is_removed(self):
        header = (ROOT / "main/apps/app_reachy/app_reachy.h").read_text()
        app = (ROOT / "main/apps/app_reachy/app_reachy.cpp").read_text()
        gui = (ROOT / "main/apps/app_reachy/gui/gui_reachy.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_reachy/gui/gui_reachy.h").read_text()
        client_h = (ROOT / "main/apps/utilities/reachy_client/reachy_client.h").read_text()
        client = (ROOT / "main/apps/utilities/reachy_client/reachy_client.cpp").read_text()

        for removed in ("VIDEO", "_fetch_video", "_fetch_frame", "_prepare_frame",
                        "_toggle_video", "last_video_fetch_ms", "last_frame_fetch_ms",
                        "renderVideo", "VideoState", "JpegFrame", "fetch_camera_jpeg",
                        "prepare_camera_jpeg_buffer", "set_video_enabled",
                        "/api/conversation/video", "/api/camera/frame"):
            self.assertNotIn(removed, header)
            self.assertNotIn(removed, app)
            self.assertNotIn(removed, gui)
            self.assertNotIn(removed, gui_h)
            self.assertNotIn(removed, client_h)
            self.assertNotIn(removed, client)


if __name__ == "__main__":
    unittest.main()
