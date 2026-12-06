/**
 * @file display.cpp
 * @brief OLED status screen of the controller (SSD1306 over I2C, U8g2)
 */

#include "display.h"

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

#include "config.h"

/* U8g2 driver for the configured size (full frame buffer, hardware I2C). */
#if (OLED_WIDTH == 128) && (OLED_HEIGHT == 64)
/** @brief Display driver */
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C s_oled(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
#elif (OLED_WIDTH == 128) && (OLED_HEIGHT == 32)
/** @brief Display driver */
static U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C s_oled(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
#elif (OLED_WIDTH == 72) && (OLED_HEIGHT == 40)
/** @brief Display driver */
static U8G2_SSD1306_72X40_ER_F_HW_I2C s_oled(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
#else
#error "OLED_WIDTH x OLED_HEIGHT: supported 128x64, 128x32, 72x40"
#endif

/** @brief true when the display answered on I2C */
static bool s_present = false;

/** @brief Small displays (height below 64) use the smaller font */
#define SMALL_SCREEN (OLED_HEIGHT < 64)

/** @brief Height of the status line in pixels */
#define STATUS_H (SMALL_SCREEN ? 8 : 11)

/** @brief Width of the column between the two stick boxes */
#define MIDDLE_W ((OLED_WIDTH >= 128) ? 24 : 6)

bool display_init(void)
{
    s_oled.setI2CAddress(OLED_I2C_ADDR << 1);
    s_oled.setBusClock(OLED_I2C_HZ);
    s_oled.begin(); /* starts Wire on PIN_OLED_SDA / PIN_OLED_SCL */

    Wire.beginTransmission((uint8_t)OLED_I2C_ADDR);
    s_present = (Wire.endTransmission() == 0);
    if (s_present)
    {
        display_message("ixRcController", "starting...");
    }
    return s_present;
}

bool display_ok(void)
{
    return s_present;
}

/** @brief Selects the text font for the screen size */
static void set_font(void)
{
    s_oled.setFont(SMALL_SCREEN ? u8g2_font_5x7_tf : u8g2_font_6x10_tf);
}

/** @brief Draws text centred horizontally, @p y = baseline */
static void draw_centered(int16_t y, const char *text)
{
    const int16_t x = (int16_t)((OLED_WIDTH - s_oled.getStrWidth(text)) / 2);
    s_oled.drawStr((x > 0) ? x : 0, y, text);
}

void display_message(const char *line1, const char *line2)
{
    if (!s_present)
    {
        return;
    }
    s_oled.clearBuffer();
    set_font();
    const int16_t h = (int16_t)s_oled.getMaxCharHeight();
    if (line2 == nullptr)
    {
        draw_centered((int16_t)((OLED_HEIGHT + h) / 2), line1);
    }
    else
    {
        draw_centered((int16_t)((OLED_HEIGHT / 2) - 2), line1);
        draw_centered((int16_t)((OLED_HEIGHT / 2) + h), line2);
    }
    s_oled.sendBuffer();
}

/**
 * @brief Draws one stick: frame, centre cross and the position dot.
 * @param x left edge
 * @param y top edge
 * @param size width = height of the box
 * @param ax X axis -1000..+1000 (positive = right)
 * @param ay Y axis -1000..+1000 (positive = up)
 */
static void draw_stick(int16_t x, int16_t y, int16_t size, int16_t ax, int16_t ay)
{
    const int16_t r = (size >= 40) ? 3 : 2;    /* dot radius */
    const int16_t half = (int16_t)(size / 2);
    const int16_t cx = (int16_t)(x + half);
    const int16_t cy = (int16_t)(y + half);
    const int16_t span = (int16_t)(half - r - 1); /* dot stays inside the frame */

    s_oled.drawFrame(x, y, size, size);
    s_oled.drawHLine(cx - 2, cy, 5);
    s_oled.drawVLine(cx, cy - 2, 5);

    const int16_t dx = (int16_t)(((int32_t)ax * span) / 1000);
    const int16_t dy = (int16_t)(((int32_t)ay * span) / 1000);
    s_oled.drawDisc(cx + dx, cy - dy, r);
}

void display_update(const display_state_t *st)
{
    if (!s_present)
    {
        return;
    }
    char text[24];
    s_oled.clearBuffer();
    set_font();
    const int16_t base = (int16_t)(STATUS_H - (SMALL_SCREEN ? 1 : 2)); /* status line baseline */

    /* Status line: link state + RSSI on the left, packets (small screens: pressed buttons) on the right. */
    if (!st->radio_ok)
    {
        snprintf(text, sizeof(text), "RADIO ERROR");
    }
    else if (st->link_ok)
    {
        snprintf(text, sizeof(text), SMALL_SCREEN ? "OK %ddB" : "LINK %ddBm", st->rssi_dbm);
    }
    else
    {
        snprintf(text, sizeof(text), "NO LINK");
    }
    s_oled.drawStr(0, base, text);

    if (!SMALL_SCREEN)
    {
        if (st->tx_errors > 0U)
        {
            snprintf(text, sizeof(text), "ERR %lu", (unsigned long)st->tx_errors);
        }
        else
        {
            snprintf(text, sizeof(text), "TX %lu", (unsigned long)st->tx_packets);
        }
    }
    else
    {
        snprintf(text, sizeof(text), "%s%s%s", ((st->buttons & RC_BTN_F1) != 0U) ? "1" : "",
                 ((st->buttons & RC_BTN_F2) != 0U) ? "2" : "", ((st->buttons & RC_BTN_F3) != 0U) ? "3" : "");
    }
    s_oled.drawStr((int16_t)(OLED_WIDTH - s_oled.getStrWidth(text)), base, text);

    /* Two stick boxes, as large as the space allows. */
    int16_t size = (int16_t)(OLED_HEIGHT - STATUS_H - 1);
    const int16_t max_w = (int16_t)((OLED_WIDTH - MIDDLE_W) / 2);
    if (size > max_w)
    {
        size = max_w;
    }
    const int16_t top = (int16_t)(STATUS_H + 1 + ((OLED_HEIGHT - STATUS_H - 1 - size) / 2));
    draw_stick(0, top, size, st->axis[RC_AXIS_J1_X], st->axis[RC_AXIS_J1_Y]);
    draw_stick((int16_t)(OLED_WIDTH - size), top, size, st->axis[RC_AXIS_J2_X], st->axis[RC_AXIS_J2_Y]);

    /* Middle column: F1..F3 (inverted when pressed) and the sequence number.
     * Small screens show the pressed buttons as digits in the status line. */
    if (!SMALL_SCREEN)
    {
        static const char *const names[3] = {"F1", "F2", "F3"};
        static const uint8_t bits[3] = {RC_BTN_F1, RC_BTN_F2, RC_BTN_F3};
        const int16_t mx = (int16_t)size + ((OLED_WIDTH - (2 * size)) - 20) / 2; /* 20 px wide column */
        const int16_t bh = 12; /* button box height */
        for (uint8_t i = 0U; i < 3U; i++)
        {
            const int16_t by = (int16_t)(top + (i * (bh + 2)));
            if ((st->buttons & bits[i]) != 0U)
            {
                s_oled.drawBox(mx, by, 20, bh);
                s_oled.setDrawColor(0);
            }
            else
            {
                s_oled.drawFrame(mx, by, 20, bh);
            }
            s_oled.drawStr(mx + 4, by + bh - 2, names[i]);
            s_oled.setDrawColor(1);
        }

        s_oled.setFont(u8g2_font_4x6_tf);
        snprintf(text, sizeof(text), "%u", st->seq);
        s_oled.drawStr((int16_t)(mx + ((20 - s_oled.getStrWidth(text)) / 2)), top + size - 2, text);
    }

    s_oled.sendBuffer();
}
