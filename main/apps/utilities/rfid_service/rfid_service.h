/**
 * @file rfid_service.h
 * @brief Boot-time singleton that owns the RC522 reader for the whole
 * device's lifetime (not tied to any app's onCreate/onDestroy). Tapping
 * the configured phone card triggers a Home Assistant turn-off action
 * regardless of which app, if any, is currently open.
 */
#pragma once
#include <cstdint>
#include <rc522.h>
#include "../../../hal/hal.h"

namespace RFID_SERVICE
{
    /**
     * @brief Create and start the RC522 reader, register the scan event
     * handler. Call exactly once, at boot, before the launcher starts.
     */
    void init(HAL::HAL* hal);

    /**
     * @brief The most recently scanned card's serial number this boot,
     * or 0 if nothing has been scanned yet.
     */
    uint64_t last_scanned_sn();

    /**
     * @brief Shared reader handle for app-level tag operations (probe /
     *        write / read). Always call pause_scan() first - the
     *        background scan task and manual tag commands must not
     *        drive the RC522 at the same time.
     */
    rc522_handle_t reader();

    /**
     * @brief Pause the background scan task. Blocks ~200ms so an
     *        in-flight poll cycle finishes before the caller starts
     *        issuing raw tag commands on the shared handle.
     */
    void pause_scan();

    /**
     * @brief Resume the background scan task after pause_scan().
     */
    void resume_scan();
}
