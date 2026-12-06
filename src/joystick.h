/**
 * @file joystick.h
 * @brief Two analog joysticks (4 axes) on the ESP32-C3 ADC
 *
 * Each axis is read with the 12-bit ADC (11 dB attenuation), averaged,
 * centred with the rest position measured by joystick_calibrate() and scaled
 * to -AXIS_MAX..+AXIS_MAX with a dead zone (see config.h).
 */

#pragma once

#include <stdint.h>

#include "rc_protocol.h"

/** @brief Sets up the ADC pins and measures the centre (sticks must be released) */
void joystick_init(void);

/** @brief Measures the rest position of all axes again (sticks released) */
void joystick_calibrate(void);

/**
 * @brief Reads all axes.
 * @param axis result, RC_AXIS_COUNT values -AXIS_MAX..+AXIS_MAX
 */
void joystick_read(int16_t axis[RC_AXIS_COUNT]);

/**
 * @brief Raw ADC value of an axis from the last joystick_read().
 * @param index RC_AXIS_xxx
 * @return 0..4095
 */
uint16_t joystick_raw(uint8_t index);

/**
 * @brief Centre measured by the last calibration.
 * @param index RC_AXIS_xxx
 * @return 0..4095
 */
uint16_t joystick_center(uint8_t index);
