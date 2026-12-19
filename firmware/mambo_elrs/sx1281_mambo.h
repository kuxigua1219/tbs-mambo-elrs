/* TBS Mambo SX1281 + SKY65383-11 FEM Driver (SPI2 + PC13/PE3/PE10/PE11 + PE6/PC0/PE14) */
#ifndef SX1281_MAMBO_H
#define SX1281_MAMBO_H

#include <stdint.h>
#include "elrs_proto.h"

/* SX1280/1281 IRQ bits */
#define SX_IRQ_TX_DONE        0x0001u
#define SX_IRQ_RX_DONE        0x0002u
#define SX_IRQ_SYNCWORD_VALID 0x0004u
#define SX_IRQ_SYNCWORD_ERR   0x0008u
#define SX_IRQ_CRC_ERROR      0x0040u
#define SX_IRQ_ALL            0xFFFFu

/* Safe Mambo TX Power Levels (strictly calibrated to TBS factory [-18..+1] dBm @ 0x080DB6BC) */
#define MAMBO_PWR_COUNT       7u
#define MAMBO_PWR_DEFAULT_IDX 1u   /* 25 mW (-18 dBm SX1281 input -> TBS factory 25mW floor) */
#define MAMBO_SX_MAX_DBM      1    /* Hard factory cap: NEVER exceed +1 dBm into SKY65383-11! */

typedef struct {
    uint16_t fw_rev;
    uint8_t  init_ok;
    uint8_t  is_flrc;
    uint8_t  payload_len;
    uint8_t  opmode;      /* 0=STDBY, 1=FS, 2=TX, 3=RX */
    uint8_t  curr_pwr_idx;
    int8_t   pwr_dbm;
    volatile int8_t pwr_pending; /* 127 = none */
    uint16_t rx_timeout_ticks;
    uint32_t curr_freq;
    int8_t   last_rssi;
    int8_t   last_snr_raw; /* LoRa: 0.25 dB units (divide by 4 for dB) */
} Sx1281State;

extern Sx1281State g_sx;

void     mambo_fem_standby(void);
void     mambo_fem_tx(void);
void     mambo_fem_rx(void);
void     mambo_set_tx_antenna(uint8_t external);

int      sx1281_begin(void);
void     sx1281_set_standby(void);
void     sx1281_set_fs(void);
void     sx1281_set_tx_done(void);
void     sx1281_config_rate(const ElrsRateEntry *rate, uint32_t init_freq,
                            uint8_t invert_iq, uint32_t flrc_sync_word,
                            uint16_t flrc_crc_seed);
void     sx1281_set_power_idx(uint8_t pwr_idx);
uint8_t  sx1281_get_power_idx(void);
void     sx1281_commit_power(void);
uint8_t  sx1281_pwr_idx_to_crsf(uint8_t pwr_idx);

void     sx1281_set_freq_reg(uint32_t regfreq);
void     sx1281_tx_nb(const uint8_t *data, uint8_t len);
void     sx1281_rx_nb(void);
uint16_t sx1281_get_irq(void);
void     sx1281_clear_irq(uint16_t mask);
int      sx1281_read_rx_packet(uint16_t irq_status, uint8_t *dst, uint8_t len);
void     sx1281_update_packet_stats(void);

#endif /* SX1281_MAMBO_H */
