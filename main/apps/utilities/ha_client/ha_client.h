/**
 * @file ha_client.h
 * @brief Thin wrapper around esp_http_client + cJSON for the Home
 * Assistant REST calls this project needs. Uses one persistent,
 * mutex-guarded esp_http_client connection for the device's whole
 * lifetime (instead of creating/destroying a client per call) - avoids
 * the ~400 byte internal-heap loss per call that previously
 * accumulated every time an HA app or RFID_SERVICE made a request,
 * eventually causing "unreachable" connect timeouts under memory
 * pressure. The mutex also makes it safe to call from RFID_SERVICE's
 * background task and an open app's task at the same time.
 */
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace HA_CLIENT
{
    /**
     * @brief Create the shared client and mutex. Call exactly once, at
     * boot, before any other HA_CLIENT function or RFID_SERVICE::init()
     * (RFID_SERVICE's scan handler calls into HA_CLIENT too).
     */
    void init();

    struct MediaPlayerState
    {
        bool ok = false;
        /* HTTP status of the state read, so callers can tell a missing
           entity (404, config drift) apart from HA being unreachable. */
        int http_status = 0;
        std::string state;   // e.g. "playing", "paused", "idle"
        std::string title;
        std::string artist;      // track performer
        std::string album_artist; // album performer; MA may populate this when track artist is absent
        std::string album;
        std::string entity_picture;            // may be an absolute CDN URL
        std::string entity_picture_local;      // HA's own media proxy (LAN, http)
        std::string media_position_updated_at; // HA ISO-8601 timestamp
        float media_position = 0.0f;           // seconds
        float media_duration = 0.0f;           // seconds
        float volume = 0.0f;                   // 0.0 - 1.0
        bool muted = false;                    // is_volume_muted
        /* MA exposes the active input here: "music_assistant", "tv",
           "airplay", ... A "tv" value means the Arc was taken over by its
           HDMI input - HA still reports state "playing" and
           media_title "TV Audio", which must not be shown as a track. */
        std::string app_id;
        std::string source;                    // human readable, e.g. "TV"
    };

    /**
     * @brief GET /api/states/{entity_id}
     */
    MediaPlayerState get_state(const char* base_url, const char* token, const char* entity_id);

    // MA's queue response can contain complete provider metadata. Keep only
    // the text and URI needed by the M5Dial, never the full response or art.
    // Every item costs ~5.7 KB on the wire (full media_item payload), and the
    // dial only shows five rows, so 10 keeps the fetch at ~57 KB instead of
    // ~92 KB - the difference between a 2 s and a 5 s queue open.
    constexpr size_t MUSIC_ASSISTANT_QUEUE_MAX_ITEMS = 10;
    constexpr size_t MUSIC_ASSISTANT_QUEUE_TITLE_BYTES = 96;
    constexpr size_t MUSIC_ASSISTANT_QUEUE_ARTIST_BYTES = 64;
    constexpr size_t MUSIC_ASSISTANT_QUEUE_URI_BYTES = 192;

    struct MusicAssistantQueueItem
    {
        char title[MUSIC_ASSISTANT_QUEUE_TITLE_BYTES] = {};
        char artist[MUSIC_ASSISTANT_QUEUE_ARTIST_BYTES] = {};
        char uri[MUSIC_ASSISTANT_QUEUE_URI_BYTES] = {};
    };

    struct MusicAssistantQueueResult
    {
        bool ok = false;
        bool truncated = false;
        bool limited = false;
        uint16_t total_count = 0;
        uint8_t item_count = 0;
        // queue_id comes from HA's music_assistant.get_queue (which only
        // returns current/next items); it is then used against the MA
        // server API to fetch the full queue and to jump playback.
        char queue_id[64] = {};
        int current_index = -1;
        uint16_t first_index = 0;
        std::array<MusicAssistantQueueItem, MUSIC_ASSISTANT_QUEUE_MAX_ITEMS> items{};

        // Reset in place. This struct is ~5.6 KB; assigning a braced
        // temporary of it from the app would overflow the 8 KB main task
        // stack that previously crashed Sonos on entry.
        void clear()
        {
            ok = false;
            truncated = false;
            limited = false;
            total_count = 0;
            item_count = 0;
            queue_id[0] = '\0';
            current_index = -1;
            first_index = 0;
            items.fill(MusicAssistantQueueItem{});
        }
    };

    /**
     * @brief Read a Music Assistant player's queue header through HA's
     * music_assistant.get_queue action: queue_id, current_index and total
     * item count. Full item text is NOT included (HA returns current/next
     * only); call get_music_assistant_queue_items afterwards.
     */
    /**
     * @brief Reserve the queue-header response buffer while the heap is still
     * contiguous. Call once at boot: the 8 KB malloc inside the app fails on
     * the fragmented heap ("insufficient memory for response"), which showed
     * up as MA QUEUE UNAVAILABLE.
     *
     * @return bytes reserved, 0 on failure.
     */
    size_t reserve_queue_buffer();

    bool get_music_assistant_queue(const char* base_url, const char* token,
                                   const char* entity_id, MusicAssistantQueueResult& result);

    /**
     * @brief Fetch the full queue item list from the Music Assistant server
     * API (player_queues/items) into result.items, starting at the given
     * absolute queue offset. result.first_index records the offset so the
     * caller can map list rows back to absolute queue positions.
     */
    bool get_music_assistant_queue_items(const char* ma_api_url, const char* ma_token,
                                         const char* queue_id, uint16_t offset,
                                         MusicAssistantQueueResult& result);

    /**
     * @brief Jump playback to a queue position via the MA server API
     * (player_queues/play_index), preserving the existing queue.
     */
    bool play_music_assistant_index(const char* ma_api_url, const char* ma_token,
                                    const char* queue_id, int queue_index);

    /**
     * @brief Immediately play a queued Music Assistant track URI through HA's
     * music_assistant.play_media action using enqueue: play.
     */
    bool play_music_assistant_item(const char* base_url, const char* token,
                                   const char* entity_id, const char* media_uri);

    /**
     * @brief TEMPORARY diagnostic: log every media_player entity_id and
     * friendly_name so the MA player for a speaker can be identified.
     */
    void log_media_player_entities(const char* base_url, const char* token);

    /**
     * @brief POST /api/services/{domain}/{service} with body {"entity_id": entity_id}
     */
    bool call_service(const char* base_url, const char* token,
                       const char* domain, const char* service, const char* entity_id);

    /**
     * @brief POST /api/services/media_player/volume_set with
     * {"entity_id": entity_id, "volume_level": volume}
     */
    bool set_volume(const char* base_url, const char* token,
                     const char* entity_id, float volume);

    /**
     * @brief media_player.volume_mute
     *
     * A muted speaker accepts volume_level but stays silent, so anything that
     * raises volume from the dial must clear the mute as well.
     */
    bool set_mute(const char* base_url, const char* token,
                  const char* entity_id, bool muted);

    /**
     * @brief media_player.select_source
     *
     * Used to take a speaker back from an HDMI/外部 input to the MA queue.
     */
    bool select_source(const char* base_url, const char* token,
                       const char* entity_id, const char* source);

    struct LightState
    {
        bool ok = false;
        bool is_on = false;
        int brightness_pct = 0;                // 0-100
        std::string effect;                    // currently active effect name (may be empty)
        std::vector<std::string> effect_list;  // available effect names (may be empty)
    };

    /**
     * @brief GET /api/states/{entity_id} for a light entity
     */
    LightState get_light_state(const char* base_url, const char* token, const char* entity_id);

    /**
     * @brief POST /api/services/light/turn_on with
     * {"entity_id": entity_id, "brightness_pct": brightness_pct}
     */
    bool set_light_brightness(const char* base_url, const char* token,
                               const char* entity_id, int brightness_pct);

    /**
     * @brief POST /api/services/light/turn_on or /turn_off (no extra fields)
     */
    bool set_light_power(const char* base_url, const char* token,
                          const char* entity_id, bool on);

    /**
     * @brief POST /api/services/light/turn_on with
     * {"entity_id": entity_id, "effect": effect_name}
     */
    bool set_light_effect(const char* base_url, const char* token,
                           const char* entity_id, const char* effect_name);

    struct SwitchState
    {
        bool ok = false;
        bool is_on = false;
    };

    /**
     * @brief GET /api/states/{entity_id} for a switch entity
     */
    SwitchState get_switch_state(const char* base_url, const char* token, const char* entity_id);

    /**
     * @brief POST /api/services/select/select_option with
     * {"entity_id": entity_id, "option": option}. Used for the master
     * bedroom light switches, which HA exposes as stateless "select"
     * toggle actuators (state always reads "unknown") rather than a
     * switch domain entity with a real on/off state.
     */
    bool select_option(const char* base_url, const char* token,
                        const char* entity_id, const char* option);

    struct NumberState
    {
        bool ok = false;
        float value = 0.0f;
        float min = 0.0f;
        float max = 100.0f;
    };

    /**
     * @brief GET /api/states/{entity_id} for a number entity. Unlike other
     * domains, HA's top-level "state" field for number entities is the
     * value itself (a numeric string), not "on"/"off".
     */
    NumberState get_number_state(const char* base_url, const char* token, const char* entity_id);

    /**
     * @brief POST /api/services/number/set_value with
     * {"entity_id": entity_id, "value": value}
     */
    bool set_number_value(const char* base_url, const char* token,
                           const char* entity_id, float value);

    struct FanState
    {
        bool ok = false;
        bool is_on = false;
        int percentage = 0;      // 0-100
        bool oscillating = false;
    };

    /**
     * @brief GET /api/states/{entity_id} for a fan entity
     */
    FanState get_fan_state(const char* base_url, const char* token, const char* entity_id);

    /**
     * @brief POST /api/services/fan/turn_on or /turn_off (no extra fields)
     */
    bool set_fan_power(const char* base_url, const char* token,
                        const char* entity_id, bool on);

    /**
     * @brief POST /api/services/fan/set_percentage with
     * {"entity_id": entity_id, "percentage": percentage}
     */
    bool set_fan_percentage(const char* base_url, const char* token,
                             const char* entity_id, int percentage);

    /**
     * @brief POST /api/services/fan/oscillate with
     * {"entity_id": entity_id, "oscillating": true/false}
     */
    bool set_fan_oscillating(const char* base_url, const char* token,
                              const char* entity_id, bool oscillating);

    struct ClimateState
    {
        bool ok = false;
        std::string hvac_mode;                 // e.g. "cool", "heat", "off", "fan_only", "dry", "auto"
        float target_temp = 0.0f;
        float current_temp = 0.0f;
        std::vector<std::string> hvac_modes;    // modes this entity actually supports
        float min_temp = 16.0f;
        float max_temp = 30.0f;
    };

    /**
     * @brief GET /api/states/{entity_id} for a climate entity. The
     * entity's top-level "state" IS the current hvac_mode itself (not
     * "on"/"off"), same shape as the number domain's value-as-state.
     */
    ClimateState get_climate_state(const char* base_url, const char* token, const char* entity_id);

    /**
     * @brief POST /api/services/climate/set_temperature with
     * {"entity_id": entity_id, "temperature": temperature}
     */
    bool set_climate_temperature(const char* base_url, const char* token,
                                  const char* entity_id, float temperature);

    /**
     * @brief POST /api/services/climate/set_hvac_mode with
     * {"entity_id": entity_id, "hvac_mode": hvac_mode}
     */
    bool set_climate_hvac_mode(const char* base_url, const char* token,
                                const char* entity_id, const char* hvac_mode);
}
