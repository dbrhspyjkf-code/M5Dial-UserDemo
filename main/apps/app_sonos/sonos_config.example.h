/**
 * @file sonos_config.example.h
 * @brief Copy this file to sonos_config.h (gitignored) and fill in real
 * values. sonos_config.h is never committed.
 */
#pragma once

#define SONOS_WIFI_SSID       "YOUR_WIFI_SSID"
#define SONOS_WIFI_PASSWORD   "YOUR_WIFI_PASSWORD"
#define SONOS_HA_BASE_URL     "http://YOUR_HA_HOST:8123"
#define SONOS_HA_TOKEN        "YOUR_LONG_LIVED_ACCESS_TOKEN"
#define SONOS_ENTITY_ID       "media_player.your_sonos_entity"

// Optional: define this when Music Assistant exposes the Sonos player under
// a different media_player entity. SONOS_ENTITY_ID remains the native Sonos
// control/state entity; this ID owns the browseable MA queue.
// #define SONOS_MA_ENTITY_ID  "media_player.your_music_assistant_player"

// Optional: Music Assistant server API for the full queue list and exact
// play_index jumps. HA's music_assistant.get_queue returns only the queue
// header (queue_id + current/next), so the browser needs these too.
// Create a long-lived token in the MA web UI (Settings -> user profile).
// #define SONOS_MA_API_URL    "http://your_ma_host:8095"
// #define SONOS_MA_API_TOKEN  "your_ma_long_lived_token"
