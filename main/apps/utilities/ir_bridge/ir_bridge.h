/**
 * @file ir_bridge.h
 * @brief Home Assistant MQTT transport for the M5Dial infrared service.
 */
#pragma once

namespace IR_BRIDGE
{
    /** Start RMT and MQTT background services after Wi-Fi is initialized. */
    void init();
}
