/* Sector 9 Persistent ELRS Config & SRAM (.ramfunc) UART4 WiFi OTA Flasher
 *
 * Hard Safety Guarantees:
 *   1. Config save erases/writes ONLY Sector 9 (0x080A0000).
 *   2. WiFi OTA erases/writes ONLY Sector 11 (0x080E0000..0x080FFFFF, SNB=11 hardcoded).
 *   3. Bootloader (Sectors 0-2), FreedomTX (Sectors 3-7), and Stock Tracer (Sector 10)
 *      are NEVER touched.
 *   4. All Flash erase/program and Sector 11 OTA streaming routines execute strictly
 *      from SRAM (.ramfunc @ 0x20015000+) with zero calls to Flash or .rodata.
 */
#ifndef FLASH_OTA_H
#define FLASH_OTA_H

#include <stdint.h>
#include <stddef.h>

#define ELRS_CFG_MAGIC      0x4746434Du /* "MCFG" */
#define ELRS_CFG_VERSION    1u
#define ELRS_PHRASE_MAX     32u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint8_t  rate_idx;      /* 0..9 (official g_elrs_rates index, default 6 = 250Hz) */
    uint8_t  tlm_ratio;     /* ElrsTlmRatio (default 0 = Std) */
    uint8_t  switch_mode;   /* ElrsSwitchMode (default 0 = Wide / 8ch) */
    uint8_t  power_idx;     /* 0..6 (10/25/50/100/250/500/1000 mW, default 1 = 25mW) */
    uint8_t  model_match;   /* 0=Off, 1=On */
    uint8_t  has_phrase;    /* 1=UID derived from phrase, 0=STM32 HW UID */
    uint8_t  dyn_power;     /* 0=Off, 1=Dyn (former reserved[0], backward-compatible) */
    uint8_t  tx_antenna;    /* 0=Internal (PE15 HIGH), 1=External (PE15 LOW) (former reserved[1]) */
    uint8_t  uid[6];
    uint8_t  pad[2];
    char     phrase[ELRS_PHRASE_MAX];
    uint32_t crc32;
    uint32_t pad_end;       /* Pad struct to exact 64 bytes -> 2048 append-only slots in Sector 9 */
} ElrsConfig;

_Static_assert(sizeof(ElrsConfig) == 64u, "ElrsConfig must be 64 bytes");

/* Dual UART4 WiFi OTA / Config Framing (500,000 baud, 8N1):
 *   1) Native binary frame (for optional standalone ESP-12S ota_1 WebUI):
 *      [0xAA][0x55][cmd:1][len_le:2][payload:len][crc32_le:4]
 *   2) CRSF extended frame (for ZERO-MOD stock Mambo WiFi ota_0 /ws <-> UART4 router):
 *      [0xC8][len][type: 0x7C/0x7A/0x32][dest=0xEE][orig][0xE5][cmd][payload...][crc8]
 *      Reply: [0xC8][len][0x7B or 0x32][dest=orig][orig=0xEE][0xE5][status][payload...][crc8]
 *      Also responds to CRSF 0x28 Device Ping with 0x29 Device Info ("Mambo ELRS OTA").
 */
#define OTA_SYNC0           0xAAu
#define OTA_SYNC1           0x55u
#define OTA_CRSF_SYNC       0xC8u
#define OTA_CRSF_ADDR_TX    0xEEu
#define OTA_CRSF_TYPE_PING  0x28u
#define OTA_CRSF_TYPE_INFO  0x29u
#define OTA_CRSF_TYPE_CMD   0x32u
#define OTA_CRSF_TYPE_MSPQ  0x7Au
#define OTA_CRSF_TYPE_MSPR  0x7Bu
#define OTA_CRSF_TYPE_MSPW  0x7Cu
#define OTA_CRSF_MAGIC      0xE5u
#define OTA_CMD_PING        0x01u
#define OTA_CMD_SET_CFG     0x02u
#define OTA_CMD_OTA_BEGIN   0x10u
#define OTA_CMD_OTA_CHUNK   0x11u
#define OTA_CMD_OTA_FINISH  0x12u
#define OTA_CMD_REBOOT_TBS  0x20u
#define OTA_CMD_REBOOT_ELRS 0x21u

#define OTA_RSP_ACK         0x80u
#define OTA_RSP_NACK        0x81u

void     elrs_cfg_load(ElrsConfig *cfg);
int      elrs_cfg_save(const ElrsConfig *cfg);

void     mambo_esp_power(int on);
void     mambo_uart4_init(void);
void     mambo_uart4_deinit(void);
void     mambo_reboot_mode(int to_elrs);

/* Non-blocking poll while in WiFi Update Mode (returns 1 if cfg updated, never returns if OTA completes) */
int      mambo_wifi_ota_poll(ElrsConfig *cfg);

#endif /* FLASH_OTA_H */
