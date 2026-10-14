/**
 * @file ir_bridge_config.example.h
 * @brief Copy to ir_bridge_config.h and set local MQTT credentials.
 */
#pragma once

#define IR_MQTT_BROKER_URI       "mqtt://192.168.1.200:1883"
#define IR_MQTT_USERNAME         "m5dial"
#define IR_MQTT_PASSWORD         "replace-with-mosquitto-password"
#define IR_MQTT_DISCOVERY_PREFIX "homeassistant"
