# ixRcController

Handheld RC transmitter built on an ESP32-C3: two analog joysticks (4 axes)
and three buttons F1..F3, sent to a model or another board over a CC1101 433 MHz
radio module.

The controller reads the sticks, scales every axis to -1000..+1000 and sends
small control packets: quickly while something moves, and slowly as a
keep-alive when nothing changes. The receiver uses the keep-alive to notice
a lost link and stop the model.

The radio settings and packet format match the CC1101 driver of
[WeActStudio_STM32F4_TestApp](https://github.com/drxcom13/WeActStudio_STM32F4_TestApp),
which already decodes these packets (`rc_receiver` module), so that board
can be used as a test receiver.

## Features

- 4 analog axes with centre calibration at power-up, dead zone, per-axis
  direction and full-range scaling to -1000..+1000.
- Buttons F1, F2, F3 with debouncing.
- CC1101 433.92 MHz, GFSK 38.4 kbaud, CRC-16, address filtering.
- Event-driven sending: up to 20 packets/s while the sticks move, a
  keep-alive every 250 ms otherwise (keeps the duty cycle under 10 %).
- Sequence numbers, so the receiver can count lost packets.
- Answers `PING` with `PONG` (link test with round trip time and RSSI).
- OLED status screen (SSD1306 128x64, I2C): both sticks as dots in boxes,
  F1..F3, link state with RSSI, packet counter.
- Automatic link check: a ping to the receiver every second; the screen
  shows `LINK -45dBm` or `NO LINK`.
- USB serial console for status, calibration and a live view.
- The radio is initialized again every 2 s if the CC1101 does not answer.

## Hardware

Board: ESP32-C3 mini v1 (LOLIN C3 Mini layout, native USB-C).

| Function           | GPIO  | Notes                                              |
|--------------------|-------|----------------------------------------------------|
| Joystick 1 X / Y   | 0 / 1 | ADC1 channel 0 / 1                                 |
| Joystick 2 X / Y   | 2 / 3 | ADC1 channel 2 / 3                                 |
| F1 button          | 10    | to GND, internal pull-up, active low               |
| F2 button          | 20    | to GND, internal pull-up (UART0 RX pin)            |
| F3 button          | 21    | to GND, internal pull-up (UART0 TX pin)            |
| CC1101 SCK         | 4     | SPI, 5 MHz, mode 0                                 |
| CC1101 GDO1 (MISO) | 5     | SPI data out of the CC1101                         |
| CC1101 SI (MOSI)   | 6     | SPI data into the CC1101                           |
| CC1101 CSN         | 7     | chip select                                        |
| CC1101 GDO0 / GDO2 | -     | not connected, the driver polls the chip over SPI  |
| OLED SDA           | 8     | I2C 400 kHz, SSD1306 at 0x3C                       |
| OLED SCL           | 9     | I2C                                                |

Wiring:

    ESP32-C3                     CC1101 module (433 MHz)
    3V3 ------------------------ VCC
    GND ------------------------ GND
    GPIO4 ---------------------- SCK
    GPIO6 ---------------------- MOSI (SI)
    GPIO5 ---------------------- MISO (SO / GDO1)
    GPIO7 ---------------------- CSN
                                 GDO0, GDO2 - not connected

    3V3 --- joystick 1 VCC, joystick 2 VCC
    GND --- joystick 1 GND, joystick 2 GND
    GPIO0 / GPIO1 --- joystick 1 VRx / VRy
    GPIO2 / GPIO3 --- joystick 2 VRx / VRy
    GPIO10 --- F1 button --- GND
    GPIO20 --- F2 button --- GND
    GPIO21 --- F3 button --- GND

    ESP32-C3                     OLED SSD1306 128x64 (I2C)
    3V3 ------------------------ VCC
    GND ------------------------ GND
    GPIO8 ---------------------- SDA
    GPIO9 ---------------------- SCL

Notes:

- Supply the joysticks and the CC1101 from 3.3 V, not 5 V.
- Always connect the 433 MHz antenna before transmitting.
- The ESP32-C3 ADC (11 dB attenuation) measures up to about 2.5 V, so the
  last part of the stick travel towards 3.3 V reads as the end value.
- GPIO2 is a strapping pin. A joystick at rest (about 1.65 V) does not
  disturb the boot; if the board ever fails to start, move this axis.
- On the LOLIN C3 Mini GPIO7 also drives the on-board LED. It lights while
  the CC1101 is not selected; this does not disturb the SPI.
- GPIO8 and GPIO9 are strapping pins and must be high at power-up; the
  pull-up resistors of the OLED module keep them high, so the board boots
  normally. GPIO9 is also the BOOT button on most boards.
- GPIO20 / GPIO21 are the UART0 pins. The serial log goes over USB, so
  they are free, but the boot ROM prints its messages on GPIO21 (TX) right
  after power-up: do not hold F3 while the board starts (or put a 1 kOhm
  resistor in series with the button).
- Release the sticks at power-up: the centre of each axis is measured then
  (and again with the `c` command).

## Configuration

Everything is in `include/config.h`:

| Define               | Default          | Meaning                                         |
|----------------------|------------------|-------------------------------------------------|
| `PIN_xxx`            | see table above  | GPIO numbers                                    |
| `AXIS_INVERT`        | `{-1, 1, 1, -1}` | direction of J1 X, J1 Y, J2 X, J2 Y             |
| `AXIS_DEADZONE`      | 30               | dead zone around the centre (output units)      |
| `AXIS_END_MARGIN`    | 80               | raw ADC counts near the ends that already give ±1000 |
| `AXIS_CHANGE_MIN`    | 8                | change that counts as movement                  |
| `RC_OWN_ADDR`        | 0x10             | own radio address                               |
| `RC_RECEIVER_ADDR`   | 0x01             | receiver address (0x00 = broadcast)             |
| `RC_MIN_INTERVAL_MS` | 50               | shortest time between packets (20 packets/s)    |
| `RC_KEEPALIVE_MS`    | 250              | keep-alive period                               |
| `RC_LINK_CHECK_MS`   | 1000             | automatic ping of the receiver (0 = off)        |
| `RC_LINK_TIMEOUT_MS` | 2500             | no PONG for this long = `NO LINK`               |
| `OLED_WIDTH` / `OLED_HEIGHT` | 128 / 64 | OLED size: 128x64, 128x32 or 72x40              |
| `OLED_I2C_ADDR`      | 0x3C             | OLED I2C address                                |
| `OLED_REFRESH_MS`    | 100              | screen refresh period                           |

Radio options (frequency, channel, output power) are in
`lib/cc1101/src/cc1101.h`: `CC1101_FREQ_HZ` (433.92 MHz), `CC1101_CHANNEL`
(0, 200 kHz steps), `CC1101_PA_POWER` (0x60 = 0 dBm; 0xC0 = +10 dBm for
longer range). Transmitter and receiver must use the same frequency and
channel.

Axis convention: 0 = stick at rest, ±1000 = end of travel. The direction
of each axis is set by `AXIS_INVERT` - if an axis works the wrong way,
change its sign there.

## Radio protocol

CC1101 packet on air: `[length][destination][source][payload]`, CRC-16
added and checked by the chips. The receiver only accepts packets for its
own address and broadcasts (0x00).

Control payload `rc_control_t` (`include/rc_protocol.h`), 11 bytes, little
endian:

| Offset | Size | Field     | Value                                   |
|--------|------|-----------|-----------------------------------------|
| 0      | 1    | `type`    | `RC_PKT_CONTROL` = 0x01                 |
| 1      | 1    | `seq`     | +1 per packet, wraps at 255             |
| 2      | 2    | `axis[0]` | joystick 1 X, -1000..+1000              |
| 4      | 2    | `axis[1]` | joystick 1 Y                            |
| 6      | 2    | `axis[2]` | joystick 2 X                            |
| 8      | 2    | `axis[3]` | joystick 2 Y                            |
| 10     | 1    | `buttons` | bit 0 = F1, bit 1 = F2, bit 2 = F3 (1 = pressed) |

When packets are sent:

- immediately (at most every 50 ms) when an axis changes by 8 or more,
  reaches the centre or an end, or a button changes;
- every 250 ms otherwise (keep-alive).

A receiver should treat about 1 s without a packet as "link lost" and put
the model into a safe state (axes 0, buttons released). Gaps in `seq`
show lost packets.

Other packets: the text `PING` is answered with `PONG`, so a ping from the
receiver (`radio ping 0x10` on the STM32 board) tests the link in both
directions. The controller itself pings the receiver every
`RC_LINK_CHECK_MS` (one 4-byte packet per second) to show the link state on
the OLED; the receiver must answer `PING` with `PONG` (the STM32 test app
does).

## OLED screen

    LINK -45dBm      TX 1234
    +--------+  F1  +--------+
    |    .   |  F2  |   +  . |      stick 1 / stick 2: dot = position,
    |   +    |  F3  |        |      cross = centre
    +--------+  37  +--------+

- top left: `LINK <RSSI>` (receiver answers), `NO LINK` or `RADIO ERROR`
- top right: packets sent (`ERR n` after send failures)
- middle: F1, F2, F3 (inverted while pressed) and the sequence number
- the screen is refreshed every 100 ms (about 25 ms of I2C per frame)

Library: U8g2 (installed by PlatformIO from `lib_deps`).

## Receiver

Copy `include/rc_protocol.h` to the receiver project. With the CC1101
driver from WeActStudio_STM32F4_TestApp:

```c
cc1101_packet_t pkt;
if (cc1101_receive(&pkt) && (pkt.len == sizeof(rc_control_t)) && (pkt.data[0] == RC_PKT_CONTROL))
{
    rc_control_t ctrl;
    memcpy(&ctrl, pkt.data, sizeof(ctrl));
    int16_t steering = ctrl.axis[RC_AXIS_J1_X];   /* -1000..+1000 */
    int16_t throttle = ctrl.axis[RC_AXIS_J2_Y];
    bool f1 = (ctrl.buttons & RC_BTN_F1) != 0U;
    bool f2 = (ctrl.buttons & RC_BTN_F2) != 0U;
    bool f3 = (ctrl.buttons & RC_BTN_F3) != 0U;
}
```

The STM32 test app does this in its `rc_receiver` module: console `rc`
(link state, lost packets, axes) and `rc live` (every packet); F1 switches
its LED mode.

## Serial console

USB serial (USB CDC), 115200. One-letter commands:

| Key | Action                                                     |
|-----|------------------------------------------------------------|
| `h` | help                                                       |
| `s` | axes (raw ADC, centre, value), F1..F3, link, OLED, radio counters |
| `c` | calibrate the stick centres (release the sticks first)     |
| `v` | live view of every sent packet on / off                    |
| `p` | ping the receiver (round trip time, RSSI, LQI)             |

Example:

    J1 X: raw 2263, centre 2261, value     0
    J1 Y: raw 2264, centre 2262, value     0
    J2 X: raw 2688, centre 2686, value     0
    J2 Y: raw 2219, centre 2219, value     0
    F1: released
    radio: TX 15 (0 errors), RX 0 (0 lost), RSSI now -102 dBm
    ping 0x01
    pong from 0x01 after 8 ms, RSSI -49 dBm, LQI 45

## Build and upload

Requires PlatformIO (VS Code extension or CLI).

    pio run                     # build
    pio run -t upload           # build and flash over USB
    pio device monitor          # serial console

The board is set as `lolin_c3_mini` (native USB, log over USB CDC). For a
board with a USB-UART chip (e.g. ESP32-C3-DevKitM-1) set
`board = esp32-c3-devkitm-1` in `platformio.ini` and remove
`-DARDUINO_USB_CDC_ON_BOOT=1`.

## Documentation

The code is documented with Doxygen comments (API of each module in its
header). To generate the HTML documentation (output `docs/html/index.html`,
not versioned):

    doxygen Doxyfile

Doxygen must be installed and on PATH (e.g. `winget install DimitriVanHeesch.Doxygen`).

## Troubleshooting

| Symptom                                   | Check                                             |
|-------------------------------------------|---------------------------------------------------|
| `CC1101 not found`                        | wiring (CSN 7, SCK 4, MOSI 6, MISO 5), 3.3 V supply |
| `radio send failed`, TX errors            | CC1101 supply, antenna                            |
| `no pong`                                 | receiver on, same frequency / channel, receiver address = `RC_RECEIVER_ADDR` |
| axis not 0 at rest                        | sticks touched at power-up - press `c`            |
| axis works the wrong way                  | sign in `AXIS_INVERT`                             |
| axis does not reach ±1000                 | raise `AXIS_END_MARGIN`                           |
| no serial output                          | board type / USB CDC setting in `platformio.ini`  |
| `OLED not found`                          | SDA 8 / SCL 9 swapped, 3.3 V, address 0x3C / 0x3D |
| `NO LINK` on the screen                   | receiver off or not answering PING, address / channel |

## Project structure

    ixRcController/
    ├── platformio.ini          board, framework, build flags
    ├── Doxyfile                Doxygen configuration (docs/html)
    ├── include/
    │   ├── config.h            pins, axis options, addresses, timing
    │   └── rc_protocol.h       packet format (shared with the receiver)
    ├── src/
    │   ├── main.cpp            loop: inputs, sending, ping, link check, console
    │   ├── display.h
    │   ├── display.cpp         OLED status screen (U8g2)
    │   ├── joystick.h
    │   └── joystick.cpp        ADC reading, calibration, dead zone, scaling
    └── lib/cc1101/src/
        ├── cc1101.h            CC1101 driver API and radio options
        └── cc1101.cpp          SPI access, configuration, send / receive

## Changelog

### 0.3 - 2026-12-06

- OLED SSD1306 128x64 on I2C (SDA 8, SCL 9): sticks, F1..F3, link state, RSSI.
- Buttons F2 (GPIO20) and F3 (GPIO21), bits 1 and 2 of `buttons`.
- Automatic link check (ping every second).

### 0.2 - 2026-12-06

- J1 X and J2 Y inverted, full ±1000 range at the stick ends (`AXIS_END_MARGIN`).
- Tested with WeActStudio_STM32F4_TestApp as the receiver: ping 8 ms,
  RSSI about -35..-50 dBm on a desk, no lost packets.

### 0.1 - 2026-12-06

- First version: joysticks, F1, CC1101 driver, control packets with
  keep-alive, ping, serial console.
