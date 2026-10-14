/**
 * @brief Copy this file to homepod_config.h (gitignored) and fill in the
 * local Home Assistant credentials plus the media_player that owns the
 * current playback queue (e.g. the Music Assistant HomePod player).
 */
#pragma once

#define HOMEPOD_WIFI_SSID       "YOUR_WIFI_SSID"
#define HOMEPOD_WIFI_PASSWORD   "YOUR_WIFI_PASSWORD"
#define HOMEPOD_HA_BASE_URL     "http://YOUR_HA_HOST:8123"
#define HOMEPOD_HA_TOKEN        "YOUR_LONG_LIVED_ACCESS_TOKEN"
#define HOMEPOD_ENTITY_ID       "media_player.your_music_assistant_player"

// Optional: the direct AirPlay/HomePod entity. When playback bypasses
// Music Assistant (e.g. Mac Music app streaming straight to the speaker),
// the MA entity stays idle while this one plays; POD then follows and
// controls the direct entity until MA becomes active again.
// #define HOMEPOD_DIRECT_ENTITY_ID "media_player.your_direct_homepod"
