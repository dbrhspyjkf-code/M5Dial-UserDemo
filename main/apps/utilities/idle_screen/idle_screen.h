/**
 * @file idle_screen.h
 * @brief Screen power management driven by inactivity.
 *
 * Three states:
 *   ON   - full brightness.
 *   DIM  - after 2 minutes without touch/encoder/button on the home screen
 *          or the screensaver, backlight drops to a low level so the dial
 *          stays readable but stops lighting the room. Any input restores
 *          full brightness. An open app never dims (see tick()).
 *   OFF  - during night hours (00:00-07:00) the screen goes fully dark
 *          after 60s of inactivity, which beats the 2-minute dim.
 *
 * The wake gesture from OFF is swallowed (first tap only lights the
 * screen); waking from DIM is passed through, because the screen was
 * still readable and swallowing would feel like a dead tap.
 */
#pragma once
#include "../../../hal/hal.h"

namespace IDLE_SCREEN
{
    /**
     * @brief Call once per loop iteration, before calling onRunning().
     *
     * @param allow_dim
     *   true  - home screen / screensaver: the 2-minute dim may fire.
     *   false - an app is open: activity is still tracked (so the dim
     *           timer restarts when the app closes) and any leftover DIM
     *           is lifted, but brightness is never lowered. The night
     *           auto-off still applies.
     *
     * @return true only on the cycle where this call just woke the
     * screen from OFF — the caller should skip onRunning() for that one
     * cycle. Returns false on every other cycle, including DIM wake-ups.
     */
    bool tick(HAL::HAL* hal, bool allow_dim = true);
}
