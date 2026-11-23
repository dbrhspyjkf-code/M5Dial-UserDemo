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
//
// MA-only setups (no native Sonos integration entity left in HA) need only
// SONOS_ENTITY_ID above, pointed at the MA player entity. A stale
// SONOS_ENTITY_ID makes every poll fail with 404, which the app reports as
// "ENTITY NOT FOUND" on screen.
// #define SONOS_MA_ENTITY_ID  "media_player.your_music_assistant_player"

// Page 2: the HomePod page of the same app (double click of the encoder
// button flips pages). Point this at the speaker's Music Assistant player
// entity so the page can browse its queue like the Sonos page does; the MA
// integration exposes one entity per MA player.
#define SONOS_POD_ENTITY_ID      "media_player.your_homepod_player"

// Optional: the direct AirPlay entity of the same speaker (Apple TV/Apple
// Music integration), followed while the MA player idles but this one plays
// (e.g. Mac Music app streaming straight to the HomePod).
// #define SONOS_POD_ALT_ENTITY_ID "media_player.your_direct_homepod"

// Optional: Music Assistant server API for the full queue list and exact
// play_index jumps. HA's music_assistant.get_queue returns only the queue
// header (queue_id + current/next), so the browser needs these too.
// Create a long-lived token in the MA web UI (Settings -> user profile).
// #define SONOS_MA_API_URL    "http://your_ma_host:8095"
// #define SONOS_MA_API_TOKEN  "your_ma_long_lived_token"

// Optional: synced-lyrics proxy (LRCLIB with a Music Assistant first source;
// the radio_relay service also serving /radio). Undefined/empty disables the
// lyrics view entirely - tapping the title/artist band then keeps its old
// show/hide-controls behaviour.
// #define SONOS_LYRICS_URL "http://your_proxy_host:8769/lyrics"
