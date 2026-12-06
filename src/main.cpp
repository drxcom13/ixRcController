/**
 * @file main.cpp
 * @brief ixRcController: two joysticks + F1..F3 buttons -> CC1101 433 MHz radio
 *
 * Loop:
 * - every RC_INPUT_PERIOD_MS: read the joysticks and the F1..F3 buttons,
 * - send an rc_control_t packet to RC_RECEIVER_ADDR when something changed
 *   (at most every RC_MIN_INTERVAL_MS) or as a keep-alive every RC_KEEPALIVE_MS,
 * - log packets received from other nodes,
 * - every RC_LINK_CHECK_MS: ping the receiver (link state and RSSI),
 * - every OLED_REFRESH_MS: draw the status screen.
 *
 * Serial console (USB, 115200): h = help, s = status, c = calibrate the
 * stick centres (sticks released), v = live view of the axes on / off,
 * p = ping the receiver.
 */

#include <Arduino.h>

#include "cc1101.h"
#include "config.h"
#include "display.h"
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
static bool s_ping_manual = false;     /**< the pending ping came from the console (log the result) */
static uint32_t s_last_check_ms = 0U;  /**< last automatic link check */
static uint32_t s_last_pong_ms = 0U;   /**< time of the last PONG from the receiver */
static bool s_pong_seen = false;       /**< at least one PONG received */
static int16_t s_link_rssi = 0;        /**< RSSI of the last PONG, dBm */
static uint32_t s_last_draw_ms = 0U;   /**< last screen refresh */
static bool s_live = false;            /**< live view of the axes */

/* ---------------------------------------------------------------- F buttons */

/** @brief Number of F buttons */
#define BUTTON_COUNT 3U

/** @brief GPIO of each button */
static const uint8_t s_btn_pins[BUTTON_COUNT] = {PIN_BTN_F1, PIN_BTN_F2, PIN_BTN_F3};
/** @brief Bit of each button in rc_control_t::buttons */
static const uint8_t s_btn_bits[BUTTON_COUNT] = {RC_BTN_F1, RC_BTN_F2, RC_BTN_F3};

static uint8_t s_btn_raw = 0U;                          /**< last raw states (bits) */
static uint8_t s_btn_state = 0U;                        /**< debounced states (RC_BTN_xxx bits) */
static uint32_t s_btn_change_ms[BUTTON_COUNT] = {0U};   /**< time of the last raw change */

/** @brief Sets up the button pins (to GND, internal pull-ups) */
static void buttons_init(void)
{
    for (uint8_t i = 0U; i < BUTTON_COUNT; i++)
    {
        pinMode(s_btn_pins[i], INPUT_PULLUP);
    }
}

/** @brief Debounces the buttons (active low) and logs every change */
static void buttons_update(uint32_t now)
{
    for (uint8_t i = 0U; i < BUTTON_COUNT; i++)
    {
        const uint8_t bit = s_btn_bits[i];
        const bool raw = (digitalRead(s_btn_pins[i]) == LOW);
        if (raw != ((s_btn_raw & bit) != 0U))
        {
            s_btn_raw ^= bit;
            s_btn_change_ms[i] = now;
        }
        if ((raw != ((s_btn_state & bit) != 0U)) && ((now - s_btn_change_ms[i]) >= BUTTON_DEBOUNCE_MS))
        {
            s_btn_state ^= bit;
            Serial.printf("F%u %s\n", (unsigned)(i + 1U), raw ? "pressed" : "released");
        }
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
        Serial.printf("#%3u  J1 %5d %5d   J2 %5d %5d   F1 %u F2 %u F3 %u\n", s_ctrl.seq, s_ctrl.axis[0],
                      s_ctrl.axis[1], s_ctrl.axis[2], s_ctrl.axis[3], (unsigned)((s_ctrl.buttons & RC_BTN_F1) != 0U),
                      (unsigned)((s_ctrl.buttons & RC_BTN_F2) != 0U), (unsigned)((s_ctrl.buttons & RC_BTN_F3) != 0U));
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
        if (s_ping_manual)
        {
            Serial.printf("pong from 0x%02X after %lu ms, RSSI %d dBm, LQI %u\n", pkt.src,
                          (unsigned long)(now - s_ping_ms), pkt.rssi_dbm, pkt.lqi);
        }
        s_ping_ms = 0U;
        s_last_pong_ms = now;
        s_pong_seen = true;
        s_link_rssi = pkt.rssi_dbm;
    }
    else
    {
        Serial.printf("radio from 0x%02X, RSSI %d dBm, %u bytes: %s\n", pkt.src, pkt.rssi_dbm, pkt.len,
                      (const char *)pkt.data);
    }
}

/**
 * @brief Sends a PING to the receiver; the PONG updates the link state.
 * @param manual true = from the console, log the result
 */
static void send_ping(bool manual)
{
    if (cc1101_send(RC_RECEIVER_ADDR, "PING", 4U))
    {
        s_ping_ms = millis();
        if (s_ping_ms == 0U)
        {
            s_ping_ms = 1U; /* 0 means "no ping pending" */
        }
        s_ping_manual = manual;
        if (manual)
        {
            Serial.printf("ping 0x%02X\n", RC_RECEIVER_ADDR);
        }
    }
}

/**
 * @brief Tells whether the receiver answered recently.
 * @param now millis()
 * @return true when a PONG came within RC_LINK_TIMEOUT_MS
 */
static bool link_ok(uint32_t now)
{
    return s_pong_seen && ((now - s_last_pong_ms) < RC_LINK_TIMEOUT_MS);
}

/** @brief Draws the OLED status screen */
static void draw_screen(uint32_t now)
{
    display_state_t st;
    memcpy(st.axis, s_axis, sizeof(st.axis));
    st.buttons = s_buttons;
    st.seq = s_ctrl.seq;
    st.radio_ok = cc1101_is_ready();
    st.link_ok = st.radio_ok && link_ok(now);
    st.rssi_dbm = s_link_rssi;
    st.tx_packets = cc1101_stats()->tx_packets;
    st.tx_errors = cc1101_stats()->tx_errors;
    display_update(&st);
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
    Serial.printf("F1: %s, F2: %s, F3: %s\n", ((s_btn_state & RC_BTN_F1) != 0U) ? "pressed" : "released",
                  ((s_btn_state & RC_BTN_F2) != 0U) ? "pressed" : "released",
                  ((s_btn_state & RC_BTN_F3) != 0U) ? "pressed" : "released");
    Serial.printf("link: %s", link_ok(millis()) ? "OK" : "no answer from the receiver");
    if (link_ok(millis()))
    {
        Serial.printf(", RSSI %d dBm", s_link_rssi);
    }
    Serial.printf("\nOLED: %s\n", display_ok() ? "OK" : "not found (SDA 8, SCL 9, address 0x3C)");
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
            send_ping(true);
            break;
        default:
            break;
        }
    }
}

/* ---------------------------------------------------------------- Arduino */

/** @brief Arduino start: serial port, F buttons, OLED, joysticks (centre calibration), radio */
void setup()
{
    Serial.begin(115200);
    delay(1500); /* time to open the USB serial monitor */
    Serial.println("\nixRcController");

    buttons_init();
    if (!display_init())
    {
        Serial.println("OLED not found (SDA 8, SCL 9, address 0x3C)");
    }
    joystick_init();
    print_status();
    radio_start();
    if (!cc1101_is_ready())
    {
        display_message("CC1101 not found", "check wiring");
        delay(1000);
    }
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
        buttons_update(now);
        s_buttons = s_btn_state;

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
        if (s_ping_manual)
        {
            Serial.println("no pong");
        }
        s_ping_ms = 0U;
    }

    if ((RC_LINK_CHECK_MS > 0U) && cc1101_is_ready() && (s_ping_ms == 0U) &&
        ((now - s_last_check_ms) >= RC_LINK_CHECK_MS))
    {
        s_last_check_ms = now;
        send_ping(false);
    }

    if (display_ok() && ((now - s_last_draw_ms) >= OLED_REFRESH_MS))
    {
        s_last_draw_ms = now;
        draw_screen(now);
    }

    console_poll();
}
