/**
 * @brief Synced-lyrics fetch/lookup for the Sonos player.
 *
 * Lines come from the LAN lyrics proxy (LRCLIB with a Music Assistant
 * first source - the same radio_relay service the Tab5 player's
 * app_player uses). One background fetch task parses the LRC timeline;
 * the player queries the active line by media position.
 */
#pragma once

#include <string>

namespace LYRICS
{
    enum class State
    {
        IDLE,      /* nothing requested yet */
        FETCHING,  /* a fetch is in flight */
        READY,     /* synced lines available */
        NONE,      /* no synced lyrics for this track (internal backoff) */
    };

    /* Point at the proxy once, at app setup. Empty/null disables the feature. */
    void configure(const char* lyrics_url);

    /* Ask for a track's lyrics. Deduplicates per artist|title; a NONE state
       retries after an internal backoff, so a slow first fetch (the proxy
       walks four LRCLIB stages for an uncached track) is not permanent. */
    void request(const std::string& title, const std::string& artist,
                 int duration_seconds);

    /* App teardown: invalidates the data and stands down an in-flight fetch
       (bounded wait) so the launcher's app-exit leak check sees a calm heap. */
    void reset();

    State state();
    /* Line active at position_seconds: -1 = no data / before the first line. */
    int index_for_position(float position_seconds);
    /* Copy line `index` (UTF-8). out is cleared when out of range. */
    void line(int index, std::string& out);
}
