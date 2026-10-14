/**
 * @file ir_service.h
 * @brief Learn and replay raw 38 kHz infrared frames through M5Dial PORT.B.
 */
#pragma once

#include <cstdint>

namespace IR_SERVICE
{
    enum class Slot : uint8_t
    {
        TvPower,
        TvVolumeUp,
        TvVolumeDown,
        AcPower,
        AcCool24,
        AcCool26,
        AcOff,
    };

    struct LearnResult
    {
        Slot slot = Slot::TvPower;
        bool ok = false;
        uint16_t symbol_count = 0;
    };

    using LearnCallback = void (*)(const LearnResult& result);

    /** Create and enable RMT channels for PORT.B: TX=GPIO2, RX=GPIO1. */
    void init();

    /** Start one bounded asynchronous learn operation for slot. */
    bool learn(Slot slot);

    /** Replay the raw frame stored in NVS for slot. */
    bool send(Slot slot);

    /** True when a complete raw frame is stored for slot. */
    bool has_code(Slot slot);

    /** Stable lowercase MQTT/NVS name for a slot. */
    const char* slot_name(Slot slot);

    /** Receive completion callbacks outside RMT ISR context. */
    void set_learn_callback(LearnCallback callback);
}
