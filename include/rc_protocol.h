/**
 * @file rc_protocol.h
 * @brief Radio protocol of ixRcController (payload of a CC1101 packet)
 *
 * The controller sends RC_PKT_CONTROL packets to RC_RECEIVER_ADDR:
 * - at most every RC_MIN_INTERVAL_MS while a stick moves or a button changes,
 * - at least every RC_KEEPALIVE_MS otherwise (the receiver can treat a gap
 *   of several keep-alive periods as "link lost" and stop the model).
 *
 * All multi-byte fields are little endian (ESP32 and STM32 both are).
 * Copy this file to the receiver project.
 */

#pragma once

#include <stdint.h>

/** @brief Packet type: control data (rc_control_t) */
#define RC_PKT_CONTROL 0x01U

/** @brief Bit in rc_control_t::buttons: F1 pressed */
#define RC_BTN_F1 0x01U

/** @brief Bit in rc_control_t::buttons: F2 pressed */
#define RC_BTN_F2 0x02U

/** @brief Bit in rc_control_t::buttons: F3 pressed */
#define RC_BTN_F3 0x04U

/** @brief Axis indexes in rc_control_t::axis */
enum
{
    RC_AXIS_J1_X = 0, /**< joystick 1, X */
    RC_AXIS_J1_Y = 1, /**< joystick 1, Y */
    RC_AXIS_J2_X = 2, /**< joystick 2, X */
    RC_AXIS_J2_Y = 3, /**< joystick 2, Y */
    RC_AXIS_COUNT = 4 /**< number of axes */
};

/** @brief Control packet, 11 bytes */
typedef struct __attribute__((packed))
{
    uint8_t type;                  /**< RC_PKT_CONTROL */
    uint8_t seq;                   /**< sequence number, +1 per packet (lost packets show as gaps) */
    int16_t axis[RC_AXIS_COUNT];   /**< -1000..+1000, 0 = centre */
    uint8_t buttons;               /**< RC_BTN_xxx bits, 1 = pressed */
} rc_control_t;
