/**
 * @file main.cpp
 * @brief ixRcController: two joysticks + F1 button -> CC1101 433 MHz radio
 *
 * Loop:
 * - every RC_INPUT_PERIOD_MS: read the joysticks and the F1 button,
 * - send an rc_control_t packet to RC_RECEIVER_ADDR when something changed
 *   (at most every RC_MIN_INTERVAL_MS) or as a keep-alive every RC_KEEPALIVE_MS,
 * - log packets received from other nodes.
 *
 * Serial console (USB, 115200): h = help, s = status, c = calibrate the
 * stick centres (sticks released), v = live view of the axes on / off,
 * p = ping the receiver.
 */

#include <Arduino.h>

#include "cc1101.h"
#include "config.h"
#include "joystick.h"
#include "rc_protocol.h"

/** @brief Retry period of the radio init when the CC1101 does not answer, ms */
#define RADIO_RETRY_MS 2000U

/** @brief CC1101 SPI pins */
static const cc1101_pins_t s_radio_pins = {PIN_CC1101_SCK, PIN_CC1101_MISO, PIN_CC1101_MOSI, PIN_CC1101_CS};

static rc_control_t s_ctrl;            /**< last sent control data */
static int16_t s_axis[RC_AXIS_COUNT];  /**< current axes */
static uint8_t s_buttons = 0U;         /**< current buttons (debounced) */
static uint32_t s_last_input_ms = 0U;  /**< last input read */
static uint32_t s_last_send_ms = 0U;   /**< last packet sent */
static uint32_t s_last_retry_ms = 0U;  /**< last radio init attempt */
static uint32_t s_ping_ms = 0U;        /**< time the ping was sent, 0 = none pending */
static bool s_live = false;            /**< live view of the axes */

/* ---------------------------------------------------------------- F1 button */

static bool s_btn_raw = false;       /**< last raw state */
static bool s_btn_state = false;     /**< debounced state */
static uint32_t s_btn_change_ms = 0; /**< time of the last raw change */

/** @brief Debounces the F1 button (active low) */
static void button_update(uint32_t now)
{
    const bool raw = (digitalRead(PIN_BTN_F1) == LOW);
    if (raw != s_btn_raw)
    {
        s_btn_raw = raw;
        s_btn_change_ms = now;
    }
    if ((raw != s_btn_state) && ((now - s_btn_change_ms) >= BUTTON_DEBOUNCE_MS))
    {
        s_btn_state = raw;
        Serial.printf("F1 %s\n", raw ? "pressed" : "released");
    }
}

/* ---------------------------------------------------------------- radio */

/** @brief Starts the radio and logs the result */
static void radio_start(void)
{
    s_last_retry_ms = millis();
    if (cc1101_init(&s_radio_pins, RC_OWN_ADDR))
    {
        const uint32_t khz = (CC1101_FREQ_HZ / 1000UL) + (200UL * cc1101_channel());
        Serial.printf("CC1101 v0x%02X, address 0x%02X -> receiver 0x%02X, %lu.%03lu MHz, RSSI now %d dBm\n",
                      cc1101_version(), cc1101_address(), RC_RECEIVER_ADDR, (unsigned long)(khz / 1000U),
                      (unsigned long)(khz % 1000U), cc1101_rssi_now());
    }
    else
    {
        Serial.println("CC1101 not found - check wiring (CSN 7, SCK 4, MOSI 6, MISO/GDO1 5) and 3.3 V");
    }
}

/** @brief Sends the current control data */
static void send_control(uint32_t now)
{
    s_ctrl.type = RC_PKT_CONTROL;
    s_ctrl.seq++;
    memcpy(s_ctrl.axis, s_axis, sizeof(s_ctrl.axis));
    s_ctrl.buttons = s_buttons;
    s_last_send_ms = now;

    if (!cc1101_send(RC_RECEIVER_ADDR, &s_ctrl, sizeof(s_ctrl)))
    {
        Serial.println("radio send failed");
    }
    if (s_live)
    {
        Serial.printf("#%3u  J1 %5d %5d   J2 %5d %5d   F1 %u\n", s_ctrl.seq, s_ctrl.axis[0], s_ctrl.axis[1],
                      s_ctrl.axis[2], s_ctrl.axis[3], (unsigned)(s_ctrl.buttons & RC_BTN_F1));
    }
}

/** @brief true when the inputs differ enough from the last sent packet */
static bool inputs_changed(void)
{
    if (s_buttons != s_ctrl.buttons)
    {
        return true;
    }
    for (uint8_t i = 0U; i < RC_AXIS_COUNT; i++)
    {
        const int16_t d = (int16_t)(s_axis[i] - s_ctrl.axis[i]);
        /* Always report reaching the centre or an end exactly. */
        if ((d >= AXIS_CHANGE_MIN) || (d <= -AXIS_CHANGE_MIN) ||
            ((d != 0) && ((s_axis[i] == 0) || (s_axis[i] == AXIS_MAX) || (s_axis[i] == -AXIS_MAX))))
        {
            return true;
        }
    }
    return false;
}

/** @brief Handles packets from other nodes (answers to ping, text) */
static void radio_poll(uint32_t now)
{
    cc1101_packet_t pkt;
    if (!cc1101_receive(&pkt))
    {
        return;
    }
    if ((pkt.len == 4U) && (memcmp(pkt.data, "PING", 4U) == 0))
    {
        (void)cc1101_send(pkt.src, "PONG", 4U);
        Serial.printf("ping from 0x%02X (RSSI %d dBm) - answered\n", pkt.src, pkt.rssi_dbm);
    }
    else if ((pkt.len == 4U) && (memcmp(pkt.data, "PONG", 4U) == 0) && (s_ping_ms != 0U))
    {
        Serial.printf("pong from 0x%02X after %lu ms, RSSI %d dBm, LQI %u\n", pkt.src,
                      (unsigned long)(now - s_ping_ms), pkt.rssi_dbm, pkt.lqi);
        s_ping_ms = 0U;
    }
    else
    {
        Serial.printf("radio from 0x%02X, RSSI %d dBm, %u bytes: %s\n", pkt.src, pkt.rssi_dbm, pkt.len,
                      (const char *)pkt.data);
    }
}

/* ---------------------------------------------------------------- console */

/** @brief Prints the state of inputs and radio */
static void print_status(void)
{
    int16_t axis[RC_AXIS_COUNT];
    joystick_read(axis);
    static const char *const names[RC_AXIS_COUNT] = {"J1 X", "J1 Y", "J2 X", "J2 Y"};
    for (uint8_t i = 0U; i < RC_AXIS_COUNT; i++)
    {
        Serial.printf("%s: raw %4u, centre %4u, value %5d\n", names[i], joystick_raw(i), joystick_center(i), axis[i]);
    }
    Serial.printf("F1: %s\n", s_btn_state ? "pressed" : "released");
    if (cc1101_is_ready())
    {
        const cc1101_stats_t *st = cc1101_stats();
        Serial.printf("radio: TX %lu (%lu errors), RX %lu (%lu lost), RSSI now %d dBm\n",
                      (unsigned long)st->tx_packets, (unsigned long)st->tx_errors, (unsigned long)st->rx_packets,
                      (unsigned long)st->rx_errors, cc1101_rssi_now());
    }
    else
    {
        Serial.println("radio: CC1101 not ready");
    }
}

/** @brief One-letter commands from the serial port */
static void console_poll(void)
{
    while (Serial.available() > 0)
    {
        switch (Serial.read())
        {
        case 'h':
        case '?':
            Serial.println("h help, s status, c calibrate centres (release sticks), v live view, p ping receiver");
            break;
        case 's':
            print_status();
            break;
        case 'c':
            joystick_calibrate();
            Serial.println("centres calibrated");
            print_status();
            break;
        case 'v':
            s_live = !s_live;
            Serial.printf("live view %s\n", s_live ? "on" : "off");
            break;
        case 'p':
            if (cc1101_send(RC_RECEIVER_ADDR, "PING", 4U))
            {
                s_ping_ms = millis();
                Serial.printf("ping 0x%02X\n", RC_RECEIVER_ADDR);
            }
            break;
        default:
            break;
        }
    }
}

/* ---------------------------------------------------------------- Arduino */

/** @brief Arduino start: serial port, F1 button, joysticks (centre calibration), radio */
void setup()
{
    Serial.begin(115200);
    delay(1500); /* time to open the USB serial monitor */
    Serial.println("\nixRcController");

    pinMode(PIN_BTN_F1, INPUT_PULLUP);
    joystick_init();
    print_status();
    radio_start();
    Serial.println("h = help");
}

/** @brief Arduino main loop: inputs, sending, received packets, radio retry, console */
void loop()
{
    const uint32_t now = millis();

    if ((now - s_last_input_ms) >= RC_INPUT_PERIOD_MS)
    {
        s_last_input_ms = now;
        joystick_read(s_axis);
        button_update(now);
        s_buttons = s_btn_state ? RC_BTN_F1 : 0U;

        if (cc1101_is_ready())
        {
            const uint32_t since = now - s_last_send_ms;
            if (((since >= RC_MIN_INTERVAL_MS) && inputs_changed()) || (since >= RC_KEEPALIVE_MS))
            {
                send_control(now);
            }
        }
    }

    if (cc1101_is_ready())
    {
        radio_poll(now);
    }
    else if ((now - s_last_retry_ms) >= RADIO_RETRY_MS)
    {
        radio_start();
    }

    if ((s_ping_ms != 0U) && ((now - s_ping_ms) > 500U))
    {
        Serial.println("no pong");
        s_ping_ms = 0U;
    }

    console_poll();
}
