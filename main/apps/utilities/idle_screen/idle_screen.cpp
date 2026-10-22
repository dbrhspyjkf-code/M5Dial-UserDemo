/**
 * @file idle_screen.cpp
 */
#include "idle_screen.h"
#include "../../common_define.h"
#include <ctime>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace IDLE_SCREEN
{
    enum class ScreenState { ON, DIM, OFF };

    static const uint32_t DIM_IDLE_MS = 2 * 60 * 1000;     /* dim after 2min, any time */
    static const uint32_t NIGHT_IDLE_MS = 60 * 1000;       /* full off after 60s at night */
    static const int ON_BRIGHTNESS = 128;
    /* Raw setBrightness() value (0-255), not a percentage of the normal
       level: 20 is about 8% of full output. */
    static const int DIM_BRIGHTNESS = 20;
    static const int NIGHT_START_H = 0;
    static const int NIGHT_END_H = 7;

    static bool s_initialized = false;
    static uint32_t s_last_activity_ms = 0;
    static int64_t s_last_encoder_count = 0;
    static ScreenState s_state = ScreenState::ON;

    /* Wall-clock read for display: prefer the SYSTEM clock - after
       any successful NTP sync it is maintained by ESP32 internally and
       never freezes. The BM8563 RTC was observed stopping (screen
       frozen at a fixed time while everything else kept running);
       RTC is only the boot-time seed when NTP has not synced yet. */
    static void _local_time(struct tm& out)
    {
        time_t now;
        time(&now);
        localtime_r(&now, &out);
    }

    static bool _is_night(HAL::HAL* hal)
    {
        struct tm time_now;
        _local_time(time_now);
        return (time_now.tm_hour >= NIGHT_START_H && time_now.tm_hour < NIGHT_END_H);
    }

    bool tick(HAL::HAL* hal, bool allow_dim)
    {
        if (!s_initialized)
        {
            s_last_activity_ms = millis();
            s_last_encoder_count = hal->encoder.getCount();
            s_initialized = true;
        }

        bool touched = hal->tp.isTouched();
        if (touched)
        {
            delay(20);
            touched = hal->tp.isTouched();
        }

        int64_t current_count = hal->encoder.getCount();
        bool encoder_moved = (current_count != s_last_encoder_count);
        s_last_encoder_count = current_count;

        bool button_pressed = !hal->encoder.btn.read();

        bool activity = touched || encoder_moved || button_pressed;

        if (activity)
        {
            s_last_activity_ms = millis();

            if (s_state == ScreenState::OFF)
            {
                hal->display.setBrightness(ON_BRIGHTNESS);
                s_state = ScreenState::ON;

                /* Absorb the wake gesture: while the screen is dark the
                   user cannot see what they are aiming at. */
                if (touched)
                {
                    while (hal->tp.isTouched())
                    {
                        hal->tp.update();
                        delay(5);
                    }
                }
                if (button_pressed)
                {
                    while (!hal->encoder.btn.read())
                        delay(5);
                }
                if (encoder_moved)
                {
                    hal->encoder.wasMoved(true);
                }

                s_last_activity_ms = millis();
                return true;
            }

            if (s_state == ScreenState::DIM)
            {
                /* Screen was still readable, so this input is a real
                   command: brighten and let the app handle it too. */
                hal->display.setBrightness(ON_BRIGHTNESS);
                s_state = ScreenState::ON;
            }

            return false;
        }

        /* Dawn reached while the screen was dark: restore it here,
           otherwise it would stay black until someone touched it. The
           idle timer restarts so the 2-minute dim does not fire at once. */
        if (s_state == ScreenState::OFF && !_is_night(hal))
        {
            hal->display.setBrightness(ON_BRIGHTNESS);
            s_state = ScreenState::ON;
            s_last_activity_ms = millis();
        }

        const uint32_t idle_ms = millis() - s_last_activity_ms;

        /* Brightness is only lowered on the home screen / screensaver. While
           an app is open the user is looking at it (now playing, a list, a
           reading page), so the 2-minute dim would just be an interruption.
           Activity above is still tracked, which keeps the dim timer fresh
           for the moment the app closes. */
        if (!allow_dim && s_state == ScreenState::DIM)
        {
            hal->display.setBrightness(ON_BRIGHTNESS);
            s_state = ScreenState::ON;
        }

        /* Night off wins over dim: 60s is shorter than the 2-minute dim,
           so the dial never sits in the dim state overnight. */
        if (s_state != ScreenState::OFF && _is_night(hal) && idle_ms > NIGHT_IDLE_MS)
        {
            hal->display.setBrightness(0);
            s_state = ScreenState::OFF;
        }
        else if (allow_dim && s_state == ScreenState::ON && idle_ms > DIM_IDLE_MS)
        {
            hal->display.setBrightness(DIM_BRIGHTNESS);
            s_state = ScreenState::DIM;
        }

        /* Stay dark: anything that re-initializes the display (e.g. the
           TP driver's L3 hardware-reset heal re-running display.init())
           restores default brightness, so re-assert screen-off every tick.
           Idempotent and cheap. */
        if (s_state == ScreenState::OFF && _is_night(hal))
            hal->display.setBrightness(0);

        return false;
    }
}
