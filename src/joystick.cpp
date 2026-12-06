/**
 * @file joystick.cpp
 * @brief Two analog joysticks (4 axes) on the ESP32-C3 ADC
 */

#include "joystick.h"

#include <Arduino.h>

#include "config.h"

/** @brief Largest ADC value (12 bit) */
#define ADC_MAX 4095

/** @brief Samples averaged by the calibration */
#define CALIB_SAMPLES 32

/** @brief ADC pin of each axis */
static const uint8_t s_pins[RC_AXIS_COUNT] = {PIN_J1_X, PIN_J1_Y, PIN_J2_X, PIN_J2_Y};
/** @brief Direction of each axis (1 or -1) */
static const int8_t s_invert[RC_AXIS_COUNT] = AXIS_INVERT;
/** @brief Rest position of each axis, raw ADC counts */
static uint16_t s_center[RC_AXIS_COUNT] = {ADC_MAX / 2, ADC_MAX / 2, ADC_MAX / 2, ADC_MAX / 2};
/** @brief Last raw ADC value of each axis */
static uint16_t s_raw[RC_AXIS_COUNT];

/** @brief Averaged ADC reading of one axis */
static uint16_t read_adc(uint8_t index, uint32_t samples)
{
    uint32_t sum = 0U;
    for (uint32_t i = 0U; i < samples; i++)
    {
        sum += (uint32_t)analogRead(s_pins[index]);
    }
    return (uint16_t)(sum / samples);
}

void joystick_init(void)
{
    analogReadResolution(12);
    for (uint8_t i = 0U; i < RC_AXIS_COUNT; i++)
    {
        analogSetPinAttenuation(s_pins[i], ADC_11db);
    }
    joystick_calibrate();
}

void joystick_calibrate(void)
{
    for (uint8_t i = 0U; i < RC_AXIS_COUNT; i++)
    {
        uint16_t c = read_adc(i, CALIB_SAMPLES);
        /* Keep the centre away from the ends, so both halves can be scaled. */
        if (c < (ADC_MAX / 4))
        {
            c = ADC_MAX / 4;
        }
        if (c > ((ADC_MAX * 3) / 4))
        {
            c = (ADC_MAX * 3) / 4;
        }
        s_center[i] = c;
    }
}

/** @brief Centred, scaled value of one axis with dead zone */
static int16_t scale(uint8_t index, uint16_t raw)
{
    const int32_t c = s_center[index];
    const int32_t d = (int32_t)raw - c;
    int32_t v = (d >= 0) ? ((d * AXIS_MAX) / (ADC_MAX - AXIS_END_MARGIN - c))
                         : ((d * AXIS_MAX) / (c - AXIS_END_MARGIN));
    if (v > AXIS_MAX)
    {
        v = AXIS_MAX;
    }
    else if (v < -AXIS_MAX)
    {
        v = -AXIS_MAX;
    }

    /* Dead zone: 0 inside, then rescale so the output still reaches AXIS_MAX. */
    const int32_t mag = (v >= 0) ? v : -v;
    if (mag <= AXIS_DEADZONE)
    {
        return 0;
    }
    int32_t out = ((mag - AXIS_DEADZONE) * AXIS_MAX) / (AXIS_MAX - AXIS_DEADZONE);
    if (out > AXIS_MAX)
    {
        out = AXIS_MAX;
    }
    v = (v >= 0) ? out : -out;
    return (int16_t)(v * s_invert[index]);
}

void joystick_read(int16_t axis[RC_AXIS_COUNT])
{
    for (uint8_t i = 0U; i < RC_AXIS_COUNT; i++)
    {
        s_raw[i] = read_adc(i, AXIS_OVERSAMPLE);
        axis[i] = scale(i, s_raw[i]);
    }
}

uint16_t joystick_raw(uint8_t index)
{
    return (index < RC_AXIS_COUNT) ? s_raw[index] : 0U;
}

uint16_t joystick_center(uint8_t index)
{
    return (index < RC_AXIS_COUNT) ? s_center[index] : 0U;
}
