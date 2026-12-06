/**
 * @file display.h
 * @brief OLED status screen of the controller (SSD1306 over I2C, U8g2)
 *
 * Screen (128x64):
 *
 *     LINK -45dBm      TX 1234     <- link state / RSSI of the last PONG, packets sent
 *     +------+   F1   +------+
 *     |  .   |   F2   |    . |     <- stick 1 and stick 2: position dot, centre cross,
 *     |      |   F3   |      |        F1..F3 inverted while pressed
 *     +------+   12   +------+     <- sequence number of the last packet
 *
 * The layout adapts to OLED_WIDTH x OLED_HEIGHT (config.h): 128x64, 128x32, 72x40.
 * Without a display (no ACK at OLED_I2C_ADDR) all calls do nothing.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "rc_protocol.h"

/** @brief Values shown on the screen */
typedef struct
{
    int16_t axis[RC_AXIS_COUNT]; /**< axes -1000..+1000 */
    uint8_t buttons;             /**< RC_BTN_xxx bits */
    uint8_t seq;                 /**< sequence number of the last packet */
    bool radio_ok;               /**< CC1101 initialized */
    bool link_ok;                /**< receiver answered a ping recently */
    int16_t rssi_dbm;            /**< RSSI of the last answer */
    uint32_t tx_packets;         /**< packets sent */
    uint32_t tx_errors;          /**< send failures */
} display_state_t;

/**
 * @brief Starts I2C and the display, shows the start screen.
 * @return false when no display answers at OLED_I2C_ADDR
 */
bool display_init(void);

/** @brief true when the display was found by display_init() */
bool display_ok(void);

/**
 * @brief Shows a short message in the middle of the screen (start, errors).
 * @param line1 first line
 * @param line2 second line (may be NULL)
 */
void display_message(const char *line1, const char *line2);

/**
 * @brief Draws the status screen (takes about 25 ms for 128x64 at 400 kHz).
 * @param st values to show
 */
void display_update(const display_state_t *st);
