/**
 * @file config.h
 * @brief ixRcController hardware and radio configuration
 *
 * Pins (ESP32-C3):
 *
 * | Function           | GPIO | Notes                                      |
 * |--------------------|------|--------------------------------------------|
 * | Joystick 1 X       | 0    | ADC1 channel 0                             |
 * | Joystick 1 Y       | 1    | ADC1 channel 1                             |
 * | Joystick 2 X       | 2    | ADC1 channel 2 (strapping pin, see README) |
 * | Joystick 2 Y       | 3    | ADC1 channel 3                             |
 * | CC1101 SCK         | 4    | SPI                                        |
 * | CC1101 GDO1 (MISO) | 5    | SPI                                        |
 * | CC1101 MOSI (SI)   | 6    | SPI                                        |
 * | CC1101 CSN         | 7    | chip select, GPIO                          |
 * | F1 button          | 10   | to GND, internal pull-up, active low       |
 *
 * GDO0 of the CC1101 is not connected - the driver polls the chip state over SPI.
 */

#pragma once

#include <stdint.h>

/* ---------------------------------------------------------------- pins */

/** @brief Joystick 1 X axis (ADC) */
#define PIN_J1_X 0
/** @brief Joystick 1 Y axis (ADC) */
#define PIN_J1_Y 1
/** @brief Joystick 2 X axis (ADC) */
#define PIN_J2_X 2
/** @brief Joystick 2 Y axis (ADC) */
#define PIN_J2_Y 3

/** @brief F1 button (to GND) */
#define PIN_BTN_F1 10

/** @brief CC1101 SPI clock */
#define PIN_CC1101_SCK 4
/** @brief CC1101 SO / GDO1 = MISO */
#define PIN_CC1101_MISO 5
/** @brief CC1101 SI = MOSI */
#define PIN_CC1101_MOSI 6
/** @brief CC1101 CSN */
#define PIN_CC1101_CS 7

/* ---------------------------------------------------------------- joysticks */

/** @brief Output range of one axis: -AXIS_MAX..+AXIS_MAX */
#define AXIS_MAX 1000

/** @brief Dead zone around the centre, in output units (0..AXIS_MAX) */
#define AXIS_DEADZONE 30

/** @brief Change of an axis (output units) that counts as movement and triggers a packet */
#define AXIS_CHANGE_MIN 8

/**
 * @brief ADC margin at both ends, raw counts: the ADC does not reach exactly
 * 0 / 4095, so values this close to an end already give -AXIS_MAX / +AXIS_MAX.
 */
#define AXIS_END_MARGIN 80

/** @brief ADC samples averaged per reading */
#define AXIS_OVERSAMPLE 4

/**
 * @brief Axis direction: 1 = as wired, -1 = inverted.
 * Order: J1 X, J1 Y, J2 X, J2 Y.
 */
#define AXIS_INVERT {-1, 1, 1, -1}

/* ---------------------------------------------------------------- radio */

/** @brief Own radio address (1..255) */
#define RC_OWN_ADDR 0x10U

/** @brief Address of the receiver (0x00 = broadcast to every receiver) */
#define RC_RECEIVER_ADDR 0x01U

/** @brief Shortest time between two control packets, ms (20 packets/s) */
#define RC_MIN_INTERVAL_MS 50U

/**
 * @brief Keep-alive: a packet is sent at least this often even when nothing
 * moves, ms. The receiver can use a missing keep-alive as "link lost".
 */
#define RC_KEEPALIVE_MS 250U

/** @brief Inputs are read this often, ms */
#define RC_INPUT_PERIOD_MS 10U

/** @brief Button debounce time, ms */
#define BUTTON_DEBOUNCE_MS 30U
