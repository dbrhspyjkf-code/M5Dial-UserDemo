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
        self.assertIn("if (suppress_idle_screen || !IDLE_SCREEN::tick(_data.hal, false))", manager)

    def test_idle_dim_only_on_home_and_screensaver(self):
        idle_h = (ROOT / "main/apps/utilities/idle_screen/idle_screen.h").read_text()
        idle = (ROOT / "main/apps/utilities/idle_screen/idle_screen.cpp").read_text()
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        main_cpp = (ROOT / "main/main.cpp").read_text()

        # The 2-minute dim belongs to the home screen and the screensaver.
        # While an app is open (Sonos, timer, wifi scan, ...) brightness must
        # not change; activity is still tracked so the timer restarts after
        # the app closes (2026-10-22).
        self.assertIn("bool tick(HAL::HAL* hal, bool allow_dim = true);", idle_h)
        self.assertIn("IDLE_SCREEN::tick(_data.hal, false)", launcher)
        self.assertIn("IDLE_SCREEN::tick(&hal)", main_cpp)
        self.assertIn("allow_dim && s_state == ScreenState::ON && idle_ms > DIM_IDLE_MS", idle)
        # A leftover DIM state is lifted when an app takes over the screen.
        self.assertIn("!allow_dim && s_state == ScreenState::DIM", idle)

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
        self.assertIn("alt_source_active", app_h)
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

    def test_sonos_survives_idle_and_always_lets_the_user_quit(self):
        app = (ROOT / "main/apps/app_sonos/app_sonos.cpp").read_text()
        client_h = (ROOT / "main/apps/utilities/ha_client/ha_client.h").read_text()

        # "Nothing playing" is a normal state, not an outage. The old fallback
        # only accepted playing/paused, so an idle speaker fell through to
        # "HOME ASSISTANT OFFLINE" after three polls (2026-10-22).
        self.assertIn("is_playback_state", app)
        self.assertIn("is_offline_state", app)
        self.assertNotIn('(media.state != "playing" && media.state != "paused")', app)
        self.assertIn("SPEAKER OFFLINE", app)
        # A stale entity id is a config problem, not an unreachable server.
        self.assertIn("ENTITY NOT FOUND", app)
        self.assertIn("http_status", client_h)
        # The error screen heals by itself instead of waiting for a tap.
        self.assertIn("const bool recovering", app)
        self.assertIn("STATUS_EXIT_TOP_Y", app)

        # The encoder button must quit from every state - gating it on
        # State::POLLING trapped the user inside the app when HA failed.
        button = app.split("bool AppSonos::_handle_encoder_button()", 1)[1].split("\n}", 1)[0]
        self.assertIn("destroyApp()", button)
        self.assertNotIn("_data.state != State::POLLING", button)
        self.assertIn("_data.state == State::POLLING && _data.view == View::QUEUE", button)

    def test_merged_player_app_flips_between_sonos_and_homepod_pages(self):
        app_h = (ROOT / "main/apps/app_sonos/app_sonos.h").read_text()
        app = (ROOT / "main/apps/app_sonos/app_sonos.cpp").read_text()
        gui_h = (ROOT / "main/apps/app_sonos/gui/gui_sonos.h").read_text()
        gui = (ROOT / "main/apps/app_sonos/gui/gui_sonos.cpp").read_text()
        config = (ROOT / "main/apps/app_sonos/sonos_config.example.h").read_text()
        launcher = (ROOT / "main/apps/launcher/launcher.cpp").read_text()
        launcher_h = (ROOT / "main/apps/launcher/launcher.h").read_text()
        render = (ROOT / "main/apps/launcher/launcher_render_callback.hpp").read_text()

        # The standalone HomePod app is gone: one launcher entry drives both
        # speakers, and the HomePod page is a dial page of the Sonos app
        # (same model as the ai-passport player's Sonos/HomePod tabs).
        self.assertFalse((ROOT / "main/apps/app_homepod").exists())
        self.assertNotIn("app_homepod", launcher_h)
        self.assertNotIn("AppHomePod", launcher)
        self.assertIn("ICON_NUM                    10", render)
        self.assertNotIn("image_data_icon_homepod", render)

        # Two speaker pages with their own entity ids, label, and queue flag.
        self.assertIn("enum class Page { SONOS = 0, HOMEPOD = 1 }", app_h)
        self.assertIn("PAGE_COUNT", app_h)
        self.assertIn("struct PageCfg", app_h)
        self.assertIn("PAGE_CFGS", app)
        self.assertIn("SONOS_POD_ENTITY_ID", config)
        self.assertIn("SONOS_POD_ENTITY_ID", app)
        self.assertIn('"HOMEPOD"', app)
        # Page switching is the encoder button's DOUBLE click; the dial stays
        # on volume, so neither gesture competes for the same hardware.
        self.assertIn("_switch_page", app_h)
        self.assertIn("DOUBLE_CLICK_MS", app)
        button = app.split("bool AppSonos::_handle_encoder_button()", 1)[1].split("\n}", 1)[0]
        self.assertIn("DOUBLE_CLICK_MS", button)
        self.assertIn("_switch_page", button)
        self.assertIn("double_click", button)
        encoder = app.split("void AppSonos::_handle_encoder()", 1)[1].split("\n}", 1)[0]
        self.assertIn("VOLUME_STEP", encoder)
        self.assertNotIn("_switch_page", encoder)
        # Vertical swipe volume stays as a coarse alternative to the dial.
        self.assertIn("vertical_swipe", app)
        self.assertIn("VOLUME_STEP", app)

        # Only a speaker MA can actually drive gets a queue browser. The
        # HomePod is AirPlay-2-only and MA's RAOP output never reaches it
        # (verified 2026-10-22), so its page must not offer a list that plays
        # silence - the swipe reports "NO MA QUEUE HERE" instead.
        self.assertIn("has_queue", app_h)
        self.assertIn("!_page().has_queue", app)
        self.assertIn("NO MA QUEUE HERE", app)
        hompod_cfg = app.split('"HOMEPOD"', 1)[1].split("}", 1)[0]
        self.assertIn("false", hompod_cfg)

        # The active page name shares the bottom status line with the volume
        # percentage. It must never be a band across the cover: a header band
        # cut through the artwork's own title text (2026-10-22).
        self.assertIn("setTabs", gui_h)
        self.assertIn("_activePageLabel", gui_h)
        self.assertIn("page_label", gui)
        self.assertIn("_active_tab", gui_h)
        self.assertNotIn("_drawTabs", gui)
        self.assertNotIn("BAND_HEIGHT", gui)

        # A muted speaker swallows volume changes: raising volume must also
        # clear the mute, and the mute state must be visible on screen.
        client_cpp = (ROOT / "main/apps/utilities/ha_client/ha_client.cpp").read_text()
        self.assertIn("set_mute", client_h := (ROOT / "main/apps/utilities/ha_client/ha_client.h").read_text())
        self.assertIn("muted", client_h)
        self.assertIn("is_volume_muted", client_cpp)
        self.assertIn("media_player/volume_mute", client_cpp)
        push = app.split("bool AppSonos::_push_volume()", 1)[1].split("\n}", 1)[0]
        self.assertIn("HA_CLIENT::set_mute", push)
        self.assertIn("volume_up_intent", push)
        self.assertIn("volume_up_intent", app_h)
        self.assertIn("MUTED", gui)
        self.assertIn("status_kind", gui)

        # The Arc can be stolen by its HDMI input: HA then keeps reporting
        # "playing" with media_title "TV Audio", and every control returns
        # HTTP 500. That state must be labelled, not rendered as a track, and
        # a control tap must take the queue back (2026-10-22).
        self.assertIn("app_id", client_cpp)
        self.assertIn("select_source", client_h)
        self.assertIn("media_player/select_source", client_cpp)
        self.assertIn("external_input", app_h)
        self.assertIn("_reclaim_queue", app_h)
        # Reclaiming must also drop the mute the TV handed down, otherwise the
        # queue resumes silently (verified on the Arc: playing + muted 1).
        reclaim = app.split("bool AppSonos::_reclaim_queue()", 1)[1].split("\n}", 1)[0]
        self.assertIn("HA_CLIENT::set_mute", reclaim)
        self.assertIn("media_play", reclaim)
        self.assertIn('"Music Assistant Queue"', app)
        self.assertIn("TV INPUT", gui)
        # A failed control call must not blank the app into the error screen.
        self.assertNotIn("PLAYBACK UPDATE FAILED", app)

        # HomePod-only behaviours carried into the merged app.
        self.assertIn("is_airplay_source_label", app)
        self.assertIn("performer_from(media)", app)
        # Metadata must be painted before the cover download/decode, otherwise
        # every track change looks laggy (2026-10-22).
        poll = app.split("void AppSonos::_handle_poll()", 1)[1].split("\n}", 1)[0]
        self.assertLess(poll.index("_render();"), poll.index("_refresh_album_art_snapshot"))
        self.assertIn("media.album_artist", app)
        self.assertIn("HA_CLIENT::get_state", app)
        self.assertIn("HA_CLIENT::set_volume", app)
        self.assertIn("POLL_MS = 2000", app)
        self.assertIn("VOLUME_DEBOUNCE_MS = 400", app)
        self.assertIn("VOLUME UPDATE FAILED", app)
        self.assertIn("ALBUM_ART::draw_via_app_cpu", app)
        # Album art must be downscaled per CDN: MA now serves Apple Music
        # artwork (mzstatic 1000x1000, ~220 KB) which the 16 KB HTTPS staging
        # buffer cannot hold, so the Sonos page showed no cover (2026-10-22).
        stream_src = (ROOT / "main/apps/utilities/album_art_stream/album_art_stream.h").read_text()
        self.assertIn("mzstatic.com/image/thumb/", stream_src)
        self.assertIn("240x240bb.jpg", stream_src)
        # ... and over plain HTTP: Apple's CDN answers http with no redirect,
        # which avoids the TLS handshake that failed on this device.
        self.assertIn('picture.replace(0, 8, "http://");', stream_src)
        # QQ covers use the same treatment generically (any R<w>x<h> -> R150x150
        # on y.qq.com / y.gtimg.cn), so switching MA's source between Apple and
        # QQ keeps covers fast.
        self.assertIn("y.gtimg.cn/", stream_src)
        self.assertIn("R300x300", stream_src)
        self.assertIn("y.qq.com/", app)
        self.assertIn("rewritable_cdn", app)
        # Small CDN copy first, HA LAN proxy as the fallback: this device
        # intermittently fails to resolve the CDN host.
        self.assertIn("art_stage", app_h)
        self.assertIn("ART_MIN_FREE_HEAP", app)
        # A failing cover must back off instead of retrying every poll (that
        # starved the encoder and made the dial feel dead).
        self.assertIn("art_retry_after_ms", app_h)
        self.assertIn("ART_MAX_FAILURES_PER_TRACK", app)
        # Small http covers are buffered and decoded from memory; only big
        # payloads stream.
        self.assertIn("short http cover", stream_src)
        self.assertIn("entity_picture_local", app_h)
        self.assertIn("HTTPS_STAGE_BYTES", stream_src)
        # The staging buffer must be reserved at boot: a lazy malloc inside
        # the poll loop fails on the fragmented heap ("no https staging
        # buffer"), which left every cover blank (2026-10-22).
        # Artwork is fetched through HA's LAN media proxy when the entity
        # offers one: the external CDN path fails intermittently with
        # ESP_ERR_HTTP_CONNECT on this WiFi, while LAN requests are fine.
        self.assertIn("entity_picture_local", (ROOT / "main/apps/utilities/ha_client/ha_client.h").read_text())
        self.assertIn("media.entity_picture_local.empty()", app)
        self.assertIn("reserve_staging", stream_src)
        # The queue header buffer is boot-reserved too: an 8 KB malloc inside
        # the app fails on the fragmented heap and surfaced as
        # "MA QUEUE UNAVAILABLE".
        client_src = (ROOT / "main/apps/utilities/ha_client/ha_client.cpp").read_text()
        self.assertIn("reserve_queue_buffer", client_src)
        self.assertIn("HA_CLIENT::reserve_queue_buffer()", (ROOT / "main/main.cpp").read_text())
        # 10 items keep the queue fetch around 57 KB instead of 92 KB.
        self.assertIn("MUSIC_ASSISTANT_QUEUE_MAX_ITEMS = 10",
                      (ROOT / "main/apps/utilities/ha_client/ha_client.h").read_text())
        # The first HTTPS attempt after entry/track change fails with status -1
        # while the TLS RX buffer is reallocated; it must be retried inside the
        # same task instead of waiting for the next 3 s poll.
        self.assertIn("fetch_draw_once", stream_src)
        self.assertIn("artwork unavailable after retry", stream_src)
        self.assertIn("ALBUM_ART::reserve_staging()", (ROOT / "main/main.cpp").read_text())
        self.assertIn("_refresh_album_art_snapshot", app)
        self.assertIn("media changed while artwork was loading", app)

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
