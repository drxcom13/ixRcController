# ixRcController

RC controller on an ESP32-C3 mini v1 board: two analog joysticks and an F1
button, sent over a CC1101 433 MHz radio.

Build system: PlatformIO, Arduino framework (espressif32).

## Hardware

| Function           | GPIO | Notes                                              |
|--------------------|------|----------------------------------------------------|
| Joystick 1 X / Y   | 0 / 1 | ADC1 channel 0 / 1                                |
| Joystick 2 X / Y   | 2 / 3 | ADC1 channel 2 / 3                                |
| F1 button          | 10   | to GND, internal pull-up, active low               |
| CC1101 SCK         | 4    | SPI, 5 MHz                                         |
| CC1101 GDO1 (MISO) | 5    | SPI                                                |
| CC1101 MOSI (SI)   | 6    | SPI                                                |
| CC1101 CSN         | 7    | chip select                                        |
| CC1101 GDO0 / GDO2 | -    | not connected, the driver polls the chip over SPI  |

Pins and options are in `include/config.h`.

Notes:

- Supply the joysticks and the CC1101 from 3.3 V (not 5 V).
- The ESP32-C3 ADC with 11 dB attenuation measures up to about 2.5 V, so
  the last part of the stick travel towards 3.3 V reads as the end value.
- GPIO2 is a strapping pin. A joystick at rest (about 1.65 V) normally does
  not disturb the boot; if the board does not start, move this axis.
- On the LOLIN C3 Mini GPIO7 also drives the on-board LED - it lights while
  the CC1101 is not selected; this does not disturb the SPI.
- The sticks must be released at power-up: the centre of each axis is
  measured then (and again with the `c` command).

## Radio

The radio settings and the packet format are the same as in the CC1101
driver of `WeActStudio_STM32F4_TestApp`, so that board can be the receiver:
433.92 MHz (channel 0), GFSK 38.4 kbaud, CRC, address filtering,
0 dBm output power (`CC1101_PA_POWER` in `lib/cc1101/src/cc1101.h`).

- Own address `RC_OWN_ADDR` = 0x10, receiver `RC_RECEIVER_ADDR` = 0x01.
- Control packet `rc_control_t` (`include/rc_protocol.h`, 11 bytes):
  type, sequence number, 4 axes -1000..+1000, button bits (F1 = bit 0).
- Sent when a stick moves or a button changes, at most 20 times per second,
  and at least every 250 ms as a keep-alive. This keeps the transmitter
  under 10 % duty cycle (433 MHz ISM band rules in the EU).
- Answers `PING` packets with `PONG`.

## Serial console

USB serial, 115200. One-letter commands:

- `h` - help
- `s` - axes (raw, centre, value), F1, radio counters
- `c` - calibrate the stick centres (release the sticks first)
- `v` - live view of every sent packet on / off
- `p` - ping the receiver (round trip time and RSSI)

## Build and upload

    pio run
    pio run -t upload
    pio device monitor

or the PlatformIO buttons in VS Code.

The board is set as `lolin_c3_mini` (native USB, serial log over USB CDC).
For a board with a USB-UART chip (e.g. ESP32-C3-DevKitM-1) change
`board = esp32-c3-devkitm-1` in `platformio.ini` and remove
`-DARDUINO_USB_CDC_ON_BOOT=1`.

## Project structure

- `src/main.cpp` - loop: inputs, sending, console
- `src/joystick.*` - ADC reading, centre calibration, dead zone, scaling
- `include/config.h` - pins, axis options, addresses, timing
- `include/rc_protocol.h` - packet format (copy it to the receiver)
- `lib/cc1101/` - CC1101 driver (SPI, packets, RSSI / LQI)
