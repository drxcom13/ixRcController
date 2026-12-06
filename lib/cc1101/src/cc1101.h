/**
 * @file cc1101.h
 * @brief CC1101 sub-GHz radio (433 MHz modules): simple packet exchange, Arduino / ESP32
 *
 * Same radio settings and packet format as the CC1101 driver of
 * WeActStudio_STM32F4_TestApp, so both can talk to each other:
 * CC1101_FREQ_HZ (433.92 MHz) + channel * 200 kHz, GFSK 38.4 kbaud,
 * 20.6 kHz deviation, 101 kHz RX bandwidth, 4 preamble bytes,
 * sync word 0xD391, data whitening, CRC-16 (bad packets dropped by the chip).
 *
 * Packet on air: [length][destination][source][payload 0..CC1101_MAX_PAYLOAD].
 * The chip accepts only packets for its own address and broadcasts (0x00).
 *
 * GDO0 / GDO2 are not needed: cc1101_receive() polls the chip state over SPI
 * (after a packet the radio stops in IDLE with the packet in the RX FIFO).
 * The module needs 3.3 V.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

/** @brief Crystal of the module (almost all modules: 26 MHz) */
#ifndef CC1101_XTAL_HZ
#define CC1101_XTAL_HZ 26000000UL
#endif

/** @brief Base frequency (channel 0), in Hz. 433 MHz ISM band: 433.05..434.79 MHz */
#ifndef CC1101_FREQ_HZ
#define CC1101_FREQ_HZ 433920000UL
#endif

/** @brief Channel number 0..255 after init, 200 kHz apart */
#ifndef CC1101_CHANNEL
#define CC1101_CHANNEL 0U
#endif

/**
 * @brief Output power, PATABLE value for 433 MHz:
 * 0x12 = -30 dBm, 0x0E = -20 dBm, 0x1D = -15 dBm, 0x34 = -10 dBm,
 * 0x60 = 0 dBm, 0x84 = +5 dBm, 0xC8 = +7 dBm, 0xC0 = +10 dBm.
 */
#ifndef CC1101_PA_POWER
#define CC1101_PA_POWER 0x60U
#endif

/** @brief SPI clock, Hz (CC1101: max 6.5 MHz for burst access) */
#ifndef CC1101_SPI_HZ
#define CC1101_SPI_HZ 5000000UL
#endif

/** @brief Address that every node accepts */
#define CC1101_BROADCAST 0x00U

/** @brief Largest payload: 64-byte FIFO - length - destination - source - 2 status bytes */
#define CC1101_MAX_PAYLOAD 59U

/** @brief SPI pins */
typedef struct
{
    int8_t sck;  /**< SPI clock */
    int8_t miso; /**< SO / GDO1 */
    int8_t mosi; /**< SI */
    int8_t cs;   /**< CSN */
} cc1101_pins_t;

/** @brief Received packet */
typedef struct
{
    uint8_t dst;                           /**< destination address (own or CC1101_BROADCAST) */
    uint8_t src;                           /**< address of the sender */
    uint8_t len;                           /**< payload length */
    uint8_t data[CC1101_MAX_PAYLOAD + 1U]; /**< payload, followed by a '\0' */
    int16_t rssi_dbm;                      /**< signal strength, dBm */
    uint8_t lqi;                           /**< link quality (lower = better) */
} cc1101_packet_t;

/** @brief Counters since cc1101_init() */
typedef struct
{
    uint32_t tx_packets; /**< packets sent */
    uint32_t tx_errors;  /**< send failures */
    uint32_t rx_packets; /**< good packets received */
    uint32_t rx_errors;  /**< packets lost (overflow, bad length) */
} cc1101_stats_t;

/**
 * @brief Starts SPI, resets and configures the CC1101 and starts receiving.
 * @param pins SPI pins
 * @param address own address 1..255
 * @return false when no CC1101 answers (wiring, supply)
 */
bool cc1101_init(const cc1101_pins_t *pins, uint8_t address);

/** @brief true after a successful cc1101_init() */
bool cc1101_is_ready(void);

/** @brief VERSION register (0x14 or 0x04 for the CC1101) */
uint8_t cc1101_version(void);

/** @brief Own address */
uint8_t cc1101_address(void);

/**
 * @brief Changes the channel (CC1101_FREQ_HZ + channel * 200 kHz).
 * @param channel 0..255
 * @return false when the radio is not ready
 */
bool cc1101_set_channel(uint8_t channel);

/** @brief Current channel */
uint8_t cc1101_channel(void);

/**
 * @brief Sends one packet, waits until it is out (about 2..16 ms), then back to RX.
 * @param dst destination address, CC1101_BROADCAST for all nodes
 * @param data payload
 * @param len payload length 0..CC1101_MAX_PAYLOAD
 * @return false on a bad length, a timeout or when the radio is not ready
 */
bool cc1101_send(uint8_t dst, const void *data, size_t len);

/**
 * @brief Takes a received packet, if there is one, and keeps the radio in RX.
 * Call it often from the loop.
 * @param pkt result
 * @return true when @p pkt holds a new packet
 */
bool cc1101_receive(cc1101_packet_t *pkt);

/** @brief Puts the chip to sleep; cc1101_init() wakes it again */
void cc1101_sleep(void);

/** @brief Current signal level on the channel, dBm (0 when not ready) */
int16_t cc1101_rssi_now(void);

/** @brief Packet counters */
const cc1101_stats_t *cc1101_stats(void);
