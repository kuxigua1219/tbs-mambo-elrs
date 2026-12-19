/* TBS Mambo SX1281 + SKY65383-11 FEM Driver Implementation */
#include "sx1281_mambo.h"
#include "mambo_regs.h"

Sx1281State g_sx;

/* Verified TBS Mambo factory calibration (radio.bin @ 0x080DB69C / 0x080DB6BC):
 *   Target antenna power [14, 23, 27, 30] dBm (25mW / 200mW / 500mW / 1000mW)
 *   SX1281 drive table   [-18, -18, -13, +1] dBm into high-gain SKY65383-11 (~35 dB FEM)
 * Strictly aligned 7-level ELRS table inside [-18 .. +1] dBm:
 *   0: 10 mW   -> -18 dBm (reg 0, SX1281 hardware floor)
 *   1: 25 mW   -> -18 dBm (reg 0, exact TBS factory 25 mW floor) [default]
 *   2: 50 mW   -> -17 dBm (reg 1)
 *   3: 100 mW  -> -16 dBm (reg 2)
 *   4: 250 mW  -> -15 dBm (reg 3)
 *   5: 500 mW  -> -13 dBm (reg 5, exact TBS factory 500 mW @ 0x080DB6BC[2])
 *   6: 1000 mW ->  +1 dBm (reg 19, exact TBS factory 1W @ 0x080DB6BC[3])
 */
static const int8_t  s_pwr_dbm_lut[MAMBO_PWR_COUNT]  = { -18, -18, -17, -16, -15, -13, 1 };
/* CRSF LinkStatistics uplink_TX_Power enum (crsf_protocol.h):
 * 1=10mW, 2=25mW, 8=50mW, 3=100mW, 7=250mW, 4=500mW, 5=1000mW */
static const uint8_t s_pwr_crsf_lut[MAMBO_PWR_COUNT] = { 1u, 2u, 8u, 3u, 7u, 4u, 5u };

enum { SX_OP_STDBY = 0u, SX_OP_FS = 1u, SX_OP_TX = 2u, SX_OP_RX = 3u };

/* ---- SKY65383-11 3-Pin Truth Table (verified against radio.bin) ---- */
void mambo_fem_standby(void) {
    /* PE6=0, PC0=1, PE14=0 */
    GPIOE->BSRR = (1u << (6u + 16u)) | (1u << (14u + 16u));
    GPIOC->BSRR = (1u << 0u);
}

void mambo_fem_tx(void) {
    /* PE6=1, PC0=0, PE14=0 */
    GPIOC->BSRR = (1u << (0u + 16u));
    GPIOE->BSRR = (1u << (14u + 16u)) | (1u << 6u);
}

void mambo_fem_rx(void) {
    /* PE6=1, PC0=1, PE14=1 */
    GPIOC->BSRR = (1u << 0u);
    GPIOE->BSRR = (1u << 6u) | (1u << 14u);
}

void mambo_set_tx_antenna(uint8_t external) {
    /* Verified from radio.bin @ 0x080D41D4 / 0x080D55B4:
     *   PE15 = HIGH (1) -> Internal foldable antenna (default)
     *   PE15 = LOW  (0) -> External u.FL antenna connector */
    if (external) GPIOE->BSRR = (1u << (15u + 16u));
    else          GPIOE->BSRR = (1u << 15u);
}

/* ---- SPI2 + BUSY Low-Level Helpers ---- */
static inline void sx_nss_low(void)  { GPIOE->BSRR = (1u << (3u + 16u)); }
static inline void sx_nss_high(void) { GPIOE->BSRR = (1u << 3u); }

static int sx_wait_busy(uint32_t timeout_us) {
    uint32_t t0 = mambo_micros();
    while (GPIOE->IDR & (1u << 10u)) {
        if ((uint32_t)(mambo_micros() - t0) > timeout_us) return 0;
    }
    return 1;
}

static inline uint8_t spi2_xfer(uint8_t b) {
    uint32_t t0 = mambo_micros();
    while (!(SPI2->SR & (1u << 1))) {
        if ((uint32_t)(mambo_micros() - t0) > 250u) break;
    }
    *(volatile uint8_t *)&SPI2->DR = b;
    t0 = mambo_micros();
    while (!(SPI2->SR & (1u << 0))) {
        if ((uint32_t)(mambo_micros() - t0) > 250u) break;
    }
    return *(volatile uint8_t *)&SPI2->DR;
}

static void sx_write_cmd(uint8_t cmd, const uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(1500u);
    sx_nss_low();
    (void)spi2_xfer(cmd);
    for (uint8_t i = 0; i < len; i++) (void)spi2_xfer(buf[i]);
    sx_nss_high();
}

static void sx_write_cmd1(uint8_t cmd, uint8_t arg) {
    sx_write_cmd(cmd, &arg, 1u);
}

static void sx_read_cmd(uint8_t cmd, uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(1500u);
    sx_nss_low();
    (void)spi2_xfer(cmd);
    (void)spi2_xfer(0x00u); /* status dummy byte */
    for (uint8_t i = 0; i < len; i++) buf[i] = spi2_xfer(0x00u);
    sx_nss_high();
}

static void sx_write_reg(uint16_t addr, const uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(1500u);
    sx_nss_low();
    (void)spi2_xfer(0x18u);
    (void)spi2_xfer((uint8_t)(addr >> 8));
    (void)spi2_xfer((uint8_t)(addr & 0xFFu));
    for (uint8_t i = 0; i < len; i++) (void)spi2_xfer(buf[i]);
    sx_nss_high();
}

static void sx_write_reg1(uint16_t addr, uint8_t val) {
    sx_write_reg(addr, &val, 1u);
}

static void sx_read_reg(uint16_t addr, uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(1500u);
    sx_nss_low();
    (void)spi2_xfer(0x19u);
    (void)spi2_xfer((uint8_t)(addr >> 8));
    (void)spi2_xfer((uint8_t)(addr & 0xFFu));
    (void)spi2_xfer(0x00u); /* status dummy */
    for (uint8_t i = 0; i < len; i++) buf[i] = spi2_xfer(0x00u);
    sx_nss_high();
}

static void sx_write_buf(uint8_t offset, const uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(500u);
    sx_nss_low();
    (void)spi2_xfer(0x1Au);
    (void)spi2_xfer(offset);
    for (uint8_t i = 0; i < len; i++) (void)spi2_xfer(buf[i]);
    sx_nss_high();
}

static void sx_read_buf(uint8_t offset, uint8_t *buf, uint8_t len) {
    (void)sx_wait_busy(500u);
    sx_nss_low();
    (void)spi2_xfer(0x1Bu);
    (void)spi2_xfer(offset);
    (void)spi2_xfer(0x00u); /* status dummy */
    for (uint8_t i = 0; i < len; i++) buf[i] = spi2_xfer(0x00u);
    sx_nss_high();
}

/* ---- Public Driver API ---- */
int sx1281_begin(void) {
    /* Enable GPIOB/C/E + SPI2 clocks (OR only, never disturb FreedomTX) */
    RCC_AHB1ENR |= (1u << 1) | (1u << 2) | (1u << 4);
    RCC_APB1ENR |= (1u << 14); /* SPI2EN */
    (void)RCC_APB1ENR;

    /* 1. Lock FEM to Standby BEFORE configuring outputs */
    mambo_fem_standby();
    gpio_mode(GPIOE, 6u,  1u); gpio_speed(GPIOE, 6u,  2u); gpio_pupd(GPIOE, 6u,  0u);
    gpio_mode(GPIOE, 14u, 1u); gpio_speed(GPIOE, 14u, 2u); gpio_pupd(GPIOE, 14u, 0u);
    gpio_mode(GPIOC, 0u,  1u); gpio_speed(GPIOC, 0u,  2u); gpio_pupd(GPIOC, 0u,  0u);

    /* 1b. Enable Mambo RF power rail / switch (PE1=HIGH) & TX Antenna switch (PE15=HIGH = Internal)
     *     Verified directly from stock radio.bin @ 0x080D55CC (PE1 & PE15 push-pull outputs HIGH). */
    GPIOE->BSRR = (1u << 1u) | (1u << 15u);
    gpio_mode(GPIOE, 1u,  1u); gpio_speed(GPIOE, 1u,  2u); gpio_pupd(GPIOE, 1u,  0u);
    gpio_mode(GPIOE, 15u, 1u); gpio_speed(GPIOE, 15u, 2u); gpio_pupd(GPIOE, 15u, 0u);

    /* 2. NSS(PE3)=High, RST(PC13)=High, BUSY(PE10)=In, DIO1(PE11)=In */
    sx_nss_high();
    GPIOC->BSRR = (1u << 13u);
    gpio_mode(GPIOE, 3u,  1u); gpio_speed(GPIOE, 3u,  3u); gpio_pupd(GPIOE, 3u,  0u);
    gpio_mode(GPIOC, 13u, 1u); gpio_speed(GPIOC, 13u, 2u); gpio_pupd(GPIOC, 13u, 0u);
    gpio_mode(GPIOE, 10u, 0u); gpio_pupd(GPIOE, 10u, 0u);
    gpio_mode(GPIOE, 11u, 0u); gpio_pupd(GPIOE, 11u, 0u);

    /* 3. SPI2: PB10=SCK, PC2=MISO, PC3=MOSI (AF5) */
    gpio_af(GPIOB, 10u, 5u); gpio_mode(GPIOB, 10u, 2u); gpio_speed(GPIOB, 10u, 3u); gpio_pupd(GPIOB, 10u, 0u);
    gpio_af(GPIOC, 2u,  5u); gpio_mode(GPIOC, 2u,  2u); gpio_speed(GPIOC, 2u,  3u); gpio_pupd(GPIOC, 2u,  0u);
    gpio_af(GPIOC, 3u,  5u); gpio_mode(GPIOC, 3u,  2u); gpio_speed(GPIOC, 3u,  3u); gpio_pupd(GPIOC, 3u,  0u);

    /* 4. SPI2 Master, SSM+SSI, PCLK1/8 = 5.25 MHz (BR=010), Mode 0, 8-bit */
    SPI2->CR1 = 0u;
    SPI2->CR2 = 0u;
    SPI2->CR1 = (1u << 9) | (1u << 8) | (2u << 3) | (1u << 2) | (1u << 6);

    /* 5. Hardware reset pulse on PC13 */
    GPIOC->BSRR = (1u << (13u + 16u));
    mambo_delay_us(5000u);
    GPIOC->BSRR = (1u << 13u);
    mambo_delay_us(20000u);
    if (!sx_wait_busy(50000u)) {
        g_sx.init_ok = 0u;
        return 0;
    }

    /* 6. Put in STDBY_RC and probe firmware revision (expect 0xA9B7) */
    sx_write_cmd1(0x80u, 0x00u);
    mambo_delay_us(500u);
    uint8_t ver[2] = {0u, 0u};
    sx_read_reg(0x0153u, ver, 2u);
    g_sx.fw_rev = (uint16_t)(((uint16_t)ver[0] << 8) | ver[1]);
    if (g_sx.fw_rev == 0x0000u || g_sx.fw_rev == 0xFFFFu) {
        g_sx.init_ok = 0u;
        return 0;
    }

    /* 6b. Enable SX1281 internal DC-DC regulator (verified from radio.bin @ 0x080D30CE & ELRS) */
    sx_write_cmd1(0x96u, 0x01u);

    /* 7. High-sensitivity RX LNA mode (SX1280.cpp:102) */
    uint8_t reg891 = 0u;
    sx_read_reg(0x0891u, &reg891, 1u);
    sx_write_reg1(0x0891u, (uint8_t)(reg891 | 0xC0u));

    /* 8. Enable AUTO_FS for ultra-fast TX->RX / FS transitions (SX1280.cpp:130) */
    sx_write_cmd1(0x9Eu, 0x01u);

    /* 9. Set Buffer Base Address (TX=0x00, RX=0x00) */
    uint8_t base_addr[2] = { 0x00u, 0x00u };
    sx_write_cmd(0x8Fu, base_addr, 2u);

    /* 10. Start at minimum safe TX power (-18 dBm) */
    g_sx.curr_pwr_idx = 0u;
    g_sx.pwr_dbm = 127;
    g_sx.pwr_pending = -18;
    sx1281_commit_power();

    g_sx.opmode = SX_OP_STDBY;
    g_sx.init_ok = 1u;
    return 1;
}

void sx1281_set_standby(void) {
    mambo_fem_standby();
    sx_write_cmd1(0x80u, 0x00u);
    g_sx.opmode = SX_OP_STDBY;
}

void sx1281_set_fs(void) {
    mambo_fem_standby();
    sx_write_cmd1(0xC1u, 0x00u);
    g_sx.opmode = SX_OP_FS;
}

void sx1281_set_tx_done(void) {
    /* SX1281 has AUTO_FS enabled, so hardware returns to FS on TX_DONE (SX1280.cpp:472) */
    g_sx.opmode = SX_OP_FS;
}

void sx1281_set_power_idx(uint8_t pwr_idx) {
    if (pwr_idx >= MAMBO_PWR_COUNT) pwr_idx = MAMBO_PWR_DEFAULT_IDX;
    g_sx.curr_pwr_idx = pwr_idx;
    int8_t dbm = s_pwr_dbm_lut[pwr_idx];
    if (dbm < -18) dbm = -18;
    if (dbm > MAMBO_SX_MAX_DBM) dbm = MAMBO_SX_MAX_DBM;
    /* Exact SX1280.cpp:212 guard: overwrite stale pwr_pending if reverting before TX_DONE */
    int8_t pend = g_sx.pwr_pending;
    if ((pend == 127 && g_sx.pwr_dbm != dbm) || (pend != 127 && pend != dbm)) {
        g_sx.pwr_pending = dbm;
    }
}

uint8_t sx1281_get_power_idx(void) {
    return g_sx.curr_pwr_idx;
}

void sx1281_commit_power(void) {
    if (g_sx.pwr_pending == 127) return;
    int8_t dbm = g_sx.pwr_pending;
    if (dbm < -18) dbm = -18;
    if (dbm > MAMBO_SX_MAX_DBM) dbm = MAMBO_SX_MAX_DBM;
    uint8_t buf[2] = { (uint8_t)(dbm + 18), 0x20u /* RAMP_04_US */ };
    sx_write_cmd(0x8Eu, buf, 2u);
    g_sx.pwr_dbm = dbm;
    g_sx.pwr_pending = 127;
}

uint8_t sx1281_pwr_idx_to_crsf(uint8_t pwr_idx) {
    if (pwr_idx >= MAMBO_PWR_COUNT) pwr_idx = MAMBO_PWR_DEFAULT_IDX;
    return s_pwr_crsf_lut[pwr_idx];
}

void sx1281_config_rate(const ElrsRateEntry *rate, uint32_t init_freq,
                        uint8_t invert_iq, uint32_t flrc_sync_word,
                        uint16_t flrc_crc_seed) {
    g_sx.is_flrc     = rate->is_flrc;
    g_sx.payload_len = rate->payload_len;
    g_sx.rx_timeout_ticks = (uint16_t)(((uint32_t)rate->interval_us * 1000u) / 15625u);

    sx1281_set_standby();
    sx_write_cmd1(0x8Au, rate->is_flrc ? 0x03u : 0x01u); /* SetPacketType */

    if (rate->is_flrc) {
        /* FLRC ModParams: [bw, cr, bt] (SX1280.cpp:352) */
        uint8_t mp[3] = { rate->bw, rate->cr, rate->sf };
        sx_write_cmd(0x8Bu, mp, 3u);

        /* FLRC PacketParams (SX1280.cpp:363-401) */
        uint8_t pre = rate->preamble_len;
        if (pre < 8u) pre = 8u;
        uint8_t pp[7] = {
            (uint8_t)(((pre / 4u) - 1u) << 4),
            0x04u, /* SYNC_WORD_LEN_P32S */
            0x10u, /* RX_MATCH_SYNC_WORD_1 */
            0x00u, /* FIXED_LENGTH */
            rate->payload_len,
            0x20u, /* CRC_3_BYTE */
            0x08u  /* whitening disabled */
        };
        sx_write_cmd(0x8Cu, pp, 7u);

        uint8_t seed_b[2] = { (uint8_t)(flrc_crc_seed >> 8), (uint8_t)flrc_crc_seed };
        sx_write_reg(0x09C8u, seed_b, 2u);

        uint8_t sw[4] = {
            (uint8_t)(flrc_sync_word >> 24),
            (uint8_t)(flrc_sync_word >> 16),
            (uint8_t)(flrc_sync_word >> 8),
            (uint8_t)(flrc_sync_word)
        };
        /* SX1280 Datasheet 16.4 errata (SX1280.cpp:389) */
        if ((rate->cr == 0x00u || rate->cr == 0x02u) &&
            ((sw[0] == 0x8Cu && sw[1] == 0x38u) || (sw[0] == 0x63u && sw[1] == 0x0Eu))) {
            uint8_t tmp = sw[0]; sw[0] = sw[1]; sw[1] = tmp;
            if (rate->cr == 0x02u && sw[3] <= 0x3Eu) sw[3] |= 0x80u;
        }
        sx_write_reg(0x09CFu, sw, 4u);
    } else {
        /* LoRa ModParams: [sf, bw, cr] (SX1280.cpp:305) */
        uint8_t mp[3] = { rate->sf, rate->bw, rate->cr };
        sx_write_cmd(0x8Bu, mp, 3u);

        uint8_t sf_cfg = 0x32u;
        if (rate->sf == 0x50u || rate->sf == 0x60u)      sf_cfg = 0x1Eu;
        else if (rate->sf == 0x70u || rate->sf == 0x80u) sf_cfg = 0x37u;
        sx_write_reg1(0x0925u, sf_cfg);

        /* LoRa PacketParams (SX1280.cpp:334) */
        uint8_t pp[7] = {
            rate->preamble_len,
            0x80u, /* FIXED_LENGTH (implicit header) */
            rate->payload_len,
            0x00u, /* LORA_CRC_OFF (ELRS uses software CRC14/16) */
            invert_iq ? 0x00u : 0x40u,
            0x00u,
            0x00u
        };
        sx_write_cmd(0x8Cu, pp, 7u);
    }

    sx1281_set_freq_reg(init_freq);
    sx1281_commit_power();

    /* SetDioIrqParams: IRQ mask = TX_DONE|RX_DONE|SW_VALID|SW_ERR|CRC_ERR, DIO1 = TX_DONE|RX_DONE */
    uint16_t irq_mask  = SX_IRQ_TX_DONE | SX_IRQ_RX_DONE | SX_IRQ_SYNCWORD_VALID | SX_IRQ_SYNCWORD_ERR | SX_IRQ_CRC_ERROR;
    uint16_t dio1_mask = SX_IRQ_TX_DONE | SX_IRQ_RX_DONE;
    uint8_t dio[8] = {
        (uint8_t)(irq_mask >> 8),  (uint8_t)(irq_mask & 0xFFu),
        (uint8_t)(dio1_mask >> 8), (uint8_t)(dio1_mask & 0xFFu),
        0u, 0u, 0u, 0u
    };
    sx_write_cmd(0x8Du, dio, 8u);
    sx1281_clear_irq(SX_IRQ_ALL);
    sx1281_set_fs();
}

void sx1281_set_freq_reg(uint32_t regfreq) {
    uint8_t buf[3] = {
        (uint8_t)((regfreq >> 16) & 0xFFu),
        (uint8_t)((regfreq >> 8)  & 0xFFu),
        (uint8_t)(regfreq & 0xFFu)
    };
    sx_write_cmd(0x86u, buf, 3u);
    g_sx.curr_freq = regfreq;
}

void sx1281_tx_nb(const uint8_t *data, uint8_t len) {
    if (g_sx.opmode == SX_OP_TX) {
        /* Recovery if previous TX never produced TX_DONE */
        sx1281_set_fs();
        sx1281_clear_irq(SX_IRQ_ALL);
    }
    mambo_fem_tx();
    sx_write_buf(0x00u, data, len);
    uint8_t tx_arg[3] = { 0x00u /* 15.625us */, 0xFFu, 0xFFu };
    sx_write_cmd(0x83u, tx_arg, 3u);
    g_sx.opmode = SX_OP_TX;
}

void sx1281_rx_nb(void) {
    mambo_fem_rx();
    uint16_t to = g_sx.rx_timeout_ticks;
    uint8_t rx_arg[3] = { 0x00u /* 15.625us */, (uint8_t)(to >> 8), (uint8_t)(to & 0xFFu) };
    sx_write_cmd(0x82u, rx_arg, 3u);
    g_sx.opmode = SX_OP_RX;
}

uint16_t sx1281_get_irq(void) {
    uint8_t st[2] = {0u, 0u};
    sx_read_cmd(0x15u, st, 2u);
    return (uint16_t)(((uint16_t)st[0] << 8) | st[1]);
}

void sx1281_clear_irq(uint16_t mask) {
    uint8_t b[2] = { (uint8_t)(mask >> 8), (uint8_t)(mask & 0xFFu) };
    sx_write_cmd(0x97u, b, 2u);
}

int sx1281_read_rx_packet(uint16_t irq_status, uint8_t *dst, uint8_t len) {
    g_sx.opmode = SX_OP_FS;
    if (g_sx.is_flrc) {
        if ((irq_status & SX_IRQ_CRC_ERROR) ||
            !(irq_status & SX_IRQ_SYNCWORD_VALID) ||
            (irq_status & SX_IRQ_SYNCWORD_ERR)) {
            return 0;
        }
    }
    uint8_t rx_st[2] = {0u, 0u};
    sx_read_cmd(0x17u, rx_st, 2u); /* GetRxBufferStatus -> [payloadLen, rxStartBufPtr] */
    sx_read_buf(rx_st[1], dst, len);
    return 1;
}

void sx1281_update_packet_stats(void) {
    uint8_t st[2] = {0u, 0u};
    sx_read_cmd(0x1Du, st, 2u); /* GetPacketStatus */
    if (g_sx.is_flrc) {
        g_sx.last_rssi    = (int8_t)(-(int8_t)(st[1] / 2u));
        g_sx.last_snr_raw = 0;
    } else {
        int8_t rssi = (int8_t)(-(int8_t)(st[0] / 2u));
        int8_t snr  = (int8_t)st[1];
        if (snr < 0) rssi = (int8_t)(rssi + (snr / 4));
        g_sx.last_rssi    = rssi;
        g_sx.last_snr_raw = snr;
    }
}
