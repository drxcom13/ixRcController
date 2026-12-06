/**
 * @file cc1101.cpp
 * @brief CC1101 sub-GHz radio (433 MHz modules): simple packet exchange, Arduino / ESP32
 *
 * SPI access: CSN low, wait until the chip pulls MISO low (crystal running,
 * "CHIP_RDYn"), header byte = R/W bit 7, burst bit 6, address 5..0, then data.
 * Addresses 0x30..0x3D are command strobes when written as a single byte and
 * status registers when read with the burst bit set. 0x3E = PATABLE,
 * 0x3F = TX FIFO (write) / RX FIFO (read).
 *
 * MCSM1: RX goes to IDLE after a packet (the FIFO holds exactly one packet),
 * TX goes to RX after sending. MCSM0 calibrates the synthesizer on every
 * IDLE -> RX / TX. Packets with a bad CRC are flushed by the chip
 * (CRC_AUTOFLUSH), so "IDLE with bytes in the RX FIFO" = a good packet.
 *
 * Register values: TI SmartRF Studio, 433.92 MHz, GFSK 38.4 kbaud,
 * 20.6 kHz deviation, 101.6 kHz RX filter, 26 MHz crystal.
 */

#include "cc1101.h"

#include <Arduino.h>
#include <SPI.h>
#include <string.h>

/* Register map (datasheet names, not in the Doxygen output) */
/** @cond CC1101_REGISTER_MAP */
#define REG_IOCFG2 0x00U
#define REG_IOCFG1 0x01U
#define REG_IOCFG0 0x02U
#define REG_FIFOTHR 0x03U
#define REG_SYNC1 0x04U
#define REG_SYNC0 0x05U
#define REG_PKTLEN 0x06U
#define REG_PKTCTRL1 0x07U
#define REG_PKTCTRL0 0x08U
#define REG_ADDR 0x09U
#define REG_CHANNR 0x0AU
#define REG_FSCTRL1 0x0BU
#define REG_FSCTRL0 0x0CU
#define REG_FREQ2 0x0DU
#define REG_FREQ1 0x0EU
#define REG_FREQ0 0x0FU
#define REG_MDMCFG4 0x10U
#define REG_MDMCFG3 0x11U
#define REG_MDMCFG2 0x12U
#define REG_MDMCFG1 0x13U
#define REG_MDMCFG0 0x14U
#define REG_DEVIATN 0x15U
#define REG_MCSM2 0x16U
#define REG_MCSM1 0x17U
#define REG_MCSM0 0x18U
#define REG_FOCCFG 0x19U
#define REG_BSCFG 0x1AU
#define REG_AGCCTRL2 0x1BU
#define REG_AGCCTRL1 0x1CU
#define REG_AGCCTRL0 0x1DU
#define REG_FREND1 0x21U
#define REG_FREND0 0x22U
#define REG_FSCAL3 0x23U
#define REG_FSCAL2 0x24U
#define REG_FSCAL1 0x25U
#define REG_FSCAL0 0x26U
#define REG_TEST2 0x2CU
#define REG_TEST1 0x2DU
#define REG_TEST0 0x2EU
#define REG_PATABLE 0x3EU
#define REG_FIFO 0x3FU

#define CMD_SRES 0x30U  /* reset */
#define CMD_SRX 0x34U   /* enable RX */
#define CMD_STX 0x35U   /* enable TX */
#define CMD_SIDLE 0x36U /* exit RX / TX */
#define CMD_SPWD 0x39U  /* power down when CSN goes high */
#define CMD_SFRX 0x3AU  /* flush RX FIFO */
#define CMD_SFTX 0x3BU  /* flush TX FIFO */

#define STS_PARTNUM 0x30U
#define STS_VERSION 0x31U
#define STS_RSSI 0x34U
#define STS_MARCSTATE 0x35U
#define STS_RXBYTES 0x3BU

#define MARC_IDLE 0x01U
#define MARC_RX 0x0DU
#define MARC_RXFIFO_OVERFLOW 0x11U
#define MARC_TXFIFO_UNDERFLOW 0x16U

#define HDR_READ 0x80U
#define HDR_BURST 0x40U
/** @endcond */

/** @brief Length byte on air: destination + source + payload */
#define PKT_LEN_MAX (CC1101_MAX_PAYLOAD + 2U)

/** @brief Frequency word FREQ[23:0] = f * 2^16 / f_xtal */
#define FREQ_WORD ((uint32_t)(((uint64_t)CC1101_FREQ_HZ << 16) / CC1101_XTAL_HZ))

/** @brief RSSI offset for 38.4 kbaud at 433 MHz (datasheet table 31), dB */
#define RSSI_OFFSET_DB 74

/** @brief Longest wait for MISO low (crystal start), ms */
#define READY_TIMEOUT_MS 3U

/** @brief Longest time for one packet to go out, ms */
#define TX_TIMEOUT_MS 60U

/** @brief How often cc1101_receive() looks at the chip state, ms */
#define RX_CHECK_MS 2U

static_assert((FREQ_WORD >> 24) == 0U, "CC1101_FREQ_HZ out of range");

/** @brief Register settings written by cc1101_init() (address, value) */
static const uint8_t s_config[][2] = {
    {REG_IOCFG2, 0x2EU},       /* GDO2: high impedance (not used) */
    {REG_IOCFG1, 0x2EU},       /* GDO1 = SO: high impedance while CSN is high */
    {REG_IOCFG0, 0x07U},       /* GDO0: packet with CRC OK (not connected here) */
    {REG_FIFOTHR, 0x47U},      /* ADC retention, FIFO thresholds 33 / 32 */
    {REG_SYNC1, 0xD3U},        /* sync word 0xD391 */
    {REG_SYNC0, 0x91U},
    {REG_PKTLEN, PKT_LEN_MAX}, /* longest accepted length byte */
    {REG_PKTCTRL1, 0x0EU},     /* CRC autoflush, append RSSI / LQI, address check + 0x00 broadcast */
    {REG_PKTCTRL0, 0x45U},     /* whitening, CRC on, variable length */
    {REG_FSCTRL1, 0x06U},      /* IF 152 kHz */
    {REG_FSCTRL0, 0x00U},
    {REG_FREQ2, (uint8_t)(FREQ_WORD >> 16)},
    {REG_FREQ1, (uint8_t)(FREQ_WORD >> 8)},
    {REG_FREQ0, (uint8_t)FREQ_WORD},
    {REG_MDMCFG4, 0xCAU},      /* RX filter 101.6 kHz, data rate exponent */
    {REG_MDMCFG3, 0x83U},      /* data rate 38.383 kbaud */
    {REG_MDMCFG2, 0x13U},      /* GFSK, 30/32 sync word bits */
    {REG_MDMCFG1, 0x22U},      /* 4 preamble bytes, channel spacing exponent */
    {REG_MDMCFG0, 0xF8U},      /* channel spacing 199.95 kHz */
    {REG_DEVIATN, 0x35U},      /* deviation 20.6 kHz */
    {REG_MCSM2, 0x07U},
    {REG_MCSM1, 0x03U},        /* CCA always, RX -> IDLE after a packet, TX -> RX */
    {REG_MCSM0, 0x18U},        /* calibrate IDLE -> RX / TX */
    {REG_FOCCFG, 0x16U},
    {REG_BSCFG, 0x6CU},
    {REG_AGCCTRL2, 0x43U},
    {REG_AGCCTRL1, 0x40U},
    {REG_AGCCTRL0, 0x91U},
    {REG_FREND1, 0x56U},
    {REG_FREND0, 0x10U},       /* PA power from PATABLE[0] */
    {REG_FSCAL3, 0xE9U},
    {REG_FSCAL2, 0x2AU},
    {REG_FSCAL1, 0x00U},
    {REG_FSCAL0, 0x1FU},
    {REG_TEST2, 0x81U},
    {REG_TEST1, 0x35U},
    {REG_TEST0, 0x09U},
};

static cc1101_pins_t s_pins = {-1, -1, -1, -1}; /**< SPI pins (cs < 0 = SPI not started yet) */
static bool s_ready = false;                    /**< true after a successful cc1101_init() */
static uint8_t s_version = 0U;                  /**< VERSION register read by cc1101_init() */
static uint8_t s_address = 1U;                  /**< own address */
static uint8_t s_channel = CC1101_CHANNEL;      /**< current channel */
static uint32_t s_check_ms = 0U;                /**< time of the last state check in cc1101_receive() */
static cc1101_stats_t s_stats;                  /**< packet counters */
/** @brief SPI clock, bit order and mode of the CC1101 */
static const SPISettings s_spi_settings(CC1101_SPI_HZ, MSBFIRST, SPI_MODE0);

/** @brief Waits until the chip pulls MISO low; false on a timeout */
static bool wait_miso_low(void)
{
    const uint32_t start = millis();
    while (digitalRead(s_pins.miso) == HIGH)
    {
        if ((millis() - start) > READY_TIMEOUT_MS)
        {
            return false;
        }
    }
    return true;
}

/** @brief CSN low, wait for the chip, start the SPI transaction */
static bool begin(void)
{
    SPI.beginTransaction(s_spi_settings);
    digitalWrite(s_pins.cs, LOW);
    if (!wait_miso_low())
    {
        digitalWrite(s_pins.cs, HIGH);
        SPI.endTransaction();
        return false;
    }
    return true;
}

/** @brief CSN high, end the SPI transaction */
static void end(void)
{
    digitalWrite(s_pins.cs, HIGH);
    SPI.endTransaction();
}

/** @brief Sends a command strobe */
static bool strobe(uint8_t cmd)
{
    if (!begin())
    {
        return false;
    }
    (void)SPI.transfer(cmd);
    end();
    return true;
}

/** @brief Writes consecutive registers (burst) or the TX FIFO */
static bool write_regs(uint8_t addr, const uint8_t *data, size_t len)
{
    if (!begin())
    {
        return false;
    }
    (void)SPI.transfer((uint8_t)(addr | ((len > 1U) ? HDR_BURST : 0U)));
    for (size_t i = 0U; i < len; i++)
    {
        (void)SPI.transfer(data[i]);
    }
    end();
    return true;
}

/** @brief Writes one register */
static bool write_reg(uint8_t addr, uint8_t value)
{
    return write_regs(addr, &value, 1U);
}

/** @brief Reads bytes after one complete header byte */
static bool read_raw(uint8_t hdr, uint8_t *data, size_t len)
{
    if (!begin())
    {
        return false;
    }
    (void)SPI.transfer(hdr);
    for (size_t i = 0U; i < len; i++)
    {
        data[i] = SPI.transfer(0x00U);
    }
    end();
    return true;
}

/** @brief Reads a status register (0x30..0x3D) */
static bool read_status(uint8_t addr, uint8_t *value)
{
    return read_raw((uint8_t)(addr | HDR_READ | HDR_BURST), value, 1U);
}

/** @brief Reads a changing status register until two reads agree (CC1101 errata) */
static bool read_status_stable(uint8_t addr, uint8_t *value)
{
    uint8_t prev;
    if (!read_status(addr, &prev))
    {
        return false;
    }
    for (uint32_t i = 0U; i < 8U; i++)
    {
        uint8_t v;
        if (!read_status(addr, &v))
        {
            return false;
        }
        if (v == prev)
        {
            *value = v;
            return true;
        }
        prev = v;
    }
    return false;
}

/** @brief Main radio state, 0xFF on an SPI error */
static uint8_t marcstate(void)
{
    uint8_t v;
    return read_status_stable(STS_MARCSTATE, &v) ? (uint8_t)(v & 0x1FU) : 0xFFU;
}

/** @brief Goes to IDLE and waits until the chip is there */
static bool go_idle(void)
{
    if (!strobe(CMD_SIDLE))
    {
        return false;
    }
    const uint32_t start = millis();
    while (marcstate() != MARC_IDLE)
    {
        if ((millis() - start) > 5U)
        {
            return false;
        }
    }
    return true;
}

/** @brief IDLE, empty the RX FIFO, receive again */
static bool restart_rx(void)
{
    return go_idle() && strobe(CMD_SFRX) && strobe(CMD_SRX);
}

bool cc1101_init(const cc1101_pins_t *pins, uint8_t address)
{
    s_ready = false;
    s_version = 0U;
    memset(&s_stats, 0, sizeof(s_stats));
    s_address = (address == CC1101_BROADCAST) ? 1U : address;

    if (s_pins.cs < 0)
    {
        s_pins = *pins;
        pinMode(s_pins.cs, OUTPUT);
        digitalWrite(s_pins.cs, HIGH);
        SPI.begin(s_pins.sck, s_pins.miso, s_pins.mosi, -1);
    }

    /* Manual power-on reset: toggle CSN, wait 40 us, SRES, wait for MISO low. */
    digitalWrite(s_pins.cs, HIGH);
    delayMicroseconds(5);
    digitalWrite(s_pins.cs, LOW);
    delayMicroseconds(10);
    digitalWrite(s_pins.cs, HIGH);
    delayMicroseconds(45);

    if (!begin())
    {
        return false;
    }
    (void)SPI.transfer(CMD_SRES);
    const bool reset_done = wait_miso_low();
    end();
    if (!reset_done)
    {
        return false;
    }

    uint8_t partnum = 0xFFU;
    if (!read_status(STS_PARTNUM, &partnum) || !read_status(STS_VERSION, &s_version))
    {
        return false;
    }
    if ((partnum != 0x00U) || (s_version == 0x00U) || (s_version == 0xFFU))
    {
        return false;
    }

    for (size_t i = 0U; i < (sizeof(s_config) / sizeof(s_config[0])); i++)
    {
        if (!write_reg(s_config[i][0], s_config[i][1]))
        {
            return false;
        }
    }
    if (!write_reg(REG_PATABLE, CC1101_PA_POWER) || !write_reg(REG_ADDR, s_address) ||
        !write_reg(REG_CHANNR, s_channel))
    {
        return false;
    }

    /* Read one register back: proves that writes over SPI work. */
    uint8_t check = 0U;
    if (!read_raw((uint8_t)(REG_MDMCFG3 | HDR_READ), &check, 1U) || (check != 0x83U))
    {
        return false;
    }

    if (!strobe(CMD_SFTX) || !restart_rx())
    {
        return false;
    }
    s_check_ms = millis();
    s_ready = true;
    return true;
}

bool cc1101_is_ready(void)
{
    return s_ready;
}

uint8_t cc1101_version(void)
{
    return s_version;
}

uint8_t cc1101_address(void)
{
    return s_address;
}

bool cc1101_set_channel(uint8_t channel)
{
    if (!s_ready || !go_idle() || !write_reg(REG_CHANNR, channel))
    {
        return false;
    }
    s_channel = channel;
    return restart_rx();
}

uint8_t cc1101_channel(void)
{
    return s_channel;
}

bool cc1101_send(uint8_t dst, const void *data, size_t len)
{
    if (!s_ready || (len > CC1101_MAX_PAYLOAD))
    {
        return false;
    }

    uint8_t buf[PKT_LEN_MAX + 1U];
    buf[0] = (uint8_t)(len + 2U);
    buf[1] = dst;
    buf[2] = s_address;
    if (len > 0U)
    {
        memcpy(&buf[3], data, len);
    }

    bool ok = go_idle() && strobe(CMD_SFRX) && strobe(CMD_SFTX) && write_regs(REG_FIFO, buf, len + 3U) &&
              strobe(CMD_STX);
    if (ok)
    {
        ok = false;
        const uint32_t start = millis();
        while ((millis() - start) <= TX_TIMEOUT_MS)
        {
            const uint8_t state = marcstate();
            if (state == MARC_RX)
            {
                ok = true; /* packet out, listening again */
                break;
            }
            if ((state == MARC_TXFIFO_UNDERFLOW) || (state == 0xFFU))
            {
                break;
            }
        }
    }

    if (ok)
    {
        s_stats.tx_packets++;
    }
    else
    {
        s_stats.tx_errors++;
        (void)go_idle();
        (void)strobe(CMD_SFTX);
        (void)restart_rx();
    }
    return ok;
}

/** @brief RSSI register value -> dBm */
static int16_t rssi_dbm(uint8_t raw)
{
    return (int16_t)(((int16_t)(int8_t)raw / 2) - RSSI_OFFSET_DB);
}

/** @brief Reads the packet waiting in the RX FIFO, then listens again */
static bool read_packet(cc1101_packet_t *pkt, uint8_t n)
{
    uint8_t len = 0U;
    uint8_t buf[PKT_LEN_MAX + 2U];
    bool ok = read_raw((uint8_t)(REG_FIFO | HDR_READ), &len, 1U) && (len >= 2U) && (len <= PKT_LEN_MAX) &&
              ((uint8_t)(len + 3U) <= n) && read_raw((uint8_t)(REG_FIFO | HDR_READ | HDR_BURST), buf, len + 2U) &&
              ((buf[len + 1U] & 0x80U) != 0U); /* CRC OK bit */
    if (ok)
    {
        pkt->dst = buf[0];
        pkt->src = buf[1];
        pkt->len = (uint8_t)(len - 2U);
        memcpy(pkt->data, &buf[2], pkt->len);
        pkt->data[pkt->len] = 0U;
        pkt->rssi_dbm = rssi_dbm(buf[len]);
        pkt->lqi = (uint8_t)(buf[len + 1U] & 0x7FU);
        s_stats.rx_packets++;
    }
    else
    {
        s_stats.rx_errors++;
    }
    (void)restart_rx();
    return ok;
}

bool cc1101_receive(cc1101_packet_t *pkt)
{
    if (!s_ready)
    {
        return false;
    }
    const uint32_t now = millis();
    if ((now - s_check_ms) < RX_CHECK_MS)
    {
        return false;
    }
    s_check_ms = now;

    const uint8_t state = marcstate();
    if (state == MARC_RXFIFO_OVERFLOW)
    {
        s_stats.rx_errors++;
        (void)restart_rx();
        return false;
    }
    if (state != MARC_IDLE)
    {
        return false; /* RX (listening or receiving), or calibrating */
    }

    /* IDLE: a packet has ended. With CRC autoflush the FIFO is empty when the CRC was bad. */
    uint8_t n = 0U;
    if (read_status_stable(STS_RXBYTES, &n) && ((n & 0x7FU) > 0U) && ((n & 0x80U) == 0U))
    {
        return read_packet(pkt, (uint8_t)(n & 0x7FU));
    }
    (void)restart_rx();
    return false;
}

void cc1101_sleep(void)
{
    if (!s_ready)
    {
        return;
    }
    (void)go_idle();
    (void)strobe(CMD_SPWD);
    s_ready = false;
}

int16_t cc1101_rssi_now(void)
{
    uint8_t raw;
    if (!s_ready || !read_status_stable(STS_RSSI, &raw))
    {
        return 0;
    }
    return rssi_dbm(raw);
}

const cc1101_stats_t *cc1101_stats(void)
{
    return &s_stats;
}
