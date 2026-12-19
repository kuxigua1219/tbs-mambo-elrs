/* Sector 9 Persistent Config + Self-Contained SRAM (.ramfunc) Sector 11 OTA Flasher */
#include "flash_ota.h"
#include "mambo_regs.h"
#include "elrs_proto.h"
#include "sx1281_mambo.h"

#define RAMFUNC __attribute__((section(".ramfunc"), noinline))

/* ---- Freestanding memcpy/memset/memcmp in SRAM (safe even during Flash erase) ---- */
RAMFUNC void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

RAMFUNC void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

RAMFUNC int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)(*pa) - (int)(*pb);
        pa++; pb++;
    }
    return 0;
}

/* ---- Self-contained bitwise IEEE CRC32 in SRAM (zero .rodata lookup table!) ---- */
RAMFUNC static uint32_t ram_crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len) {
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= (uint32_t)buf[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

RAMFUNC static uint32_t ram_crc32(const uint8_t *buf, uint32_t len) {
    return ~ram_crc32_update(0xFFFFFFFFu, buf, len);
}

/* Self-contained bitwise CRSF CRC8 (poly 0xD5) in SRAM (zero .rodata!) */
RAMFUNC static uint8_t ram_crsf_crc8(const uint8_t *buf, uint32_t len) {
    uint8_t crc = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0xD5u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

/* ---- Self-contained STM32F407 Flash primitives in SRAM (with continuous IWDG petting!) ---- */
RAMFUNC static void ram_flash_wait(void) {
    while (FLASH->SR & (1u << 16)) { /* BSY */
        IWDG_KR = 0xAAAAu; /* Pet FreedomTX 500 ms IWDG during 128 KB sector erase! */
        __asm__ volatile ("nop");
    }
    IWDG_KR = 0xAAAAu;
}

RAMFUNC static void ram_flash_unlock(void) {
    if (FLASH->CR & (1u << 31)) { /* LOCK */
        FLASH->KEYR = 0x45670123u;
        FLASH->KEYR = 0xCDEF89ABu;
    }
}

RAMFUNC static void ram_flash_lock(void) {
    /* Flush STM32F4 Flash Data/Instruction Cache so subsequent reads see freshly written words */
    uint32_t acr = FLASH->ACR;
    FLASH->ACR = acr & ~((1u << 9) | (1u << 10));
    FLASH->ACR = (acr & ~((1u << 9) | (1u << 10))) | (1u << 11) | (1u << 12);
    FLASH->ACR = acr;
    __asm__ volatile ("dsb");
    __asm__ volatile ("isb");
    FLASH->CR |= (1u << 31);
}

RAMFUNC static int ram_flash_erase_sector(uint32_t sector_num) {
    /* 阻止 IPSCCP 常量传播：保证白名单在机器码层真实存在（S8 构建曾被整段折叠消除） */
    __asm__ volatile ("" : "+r"(sector_num));
    /* HARD WHITELIST: ONLY Sector 9 (Config) or the ELRS firmware sector may EVER be erased! */
    if (sector_num != 9u && sector_num != (uint32_t)MAMBO_ELRS_SECTOR) return 0;

    ram_flash_wait();
    /* Clear previous error flags (bits 4..8) */
    FLASH->SR = 0x000001F0u;
    /* PSIZE = 0b10 (x32 word parallelism, VDD 2.7..3.6V), SER=1, SNB=sector_num */
    FLASH->CR = (2u << 8) | (sector_num << 3) | (1u << 1);
    FLASH->CR |= (1u << 16); /* STRT */
    __asm__ volatile ("dsb");
    ram_flash_wait();
    FLASH->CR = (2u << 8); /* Clear SER */
    return ((FLASH->SR & 0x000000F0u) == 0u) ? 1 : 0;
}

RAMFUNC static int ram_flash_write_words(uint32_t dst_addr, const uint8_t *src, uint32_t len) {
    /* 阻止 IPSCCP 常量传播：保留 dst>=BASE 下界与 (dst+len)>=dst 溢出检查在机器码中 */
    __asm__ volatile ("" : "+r"(dst_addr), "+r"(len));
    /* HARD BOUNDS CHECK: only Sector 9 config or the ELRS firmware sector */
    int in_s9   = (dst_addr >= MAMBO_CFG_FLASH_BASE && (dst_addr + len) <= (MAMBO_CFG_FLASH_BASE + MAMBO_ELRS_FLASH_SIZE) && (dst_addr + len) >= dst_addr);
    int in_elrs = (dst_addr >= MAMBO_ELRS_FLASH_BASE && (dst_addr + len) <= MAMBO_ELRS_FLASH_END && (dst_addr + len) >= dst_addr);
    if (!in_s9 && !in_elrs) return 0;
    if ((dst_addr & 3u) != 0u) return 0;

    ram_flash_wait();
    FLASH->SR = 0x000001F0u;
    FLASH->CR = (2u << 8) | (1u << 0); /* PSIZE=x32, PG=1 */

    uint32_t off = 0u;
    while (off < len) {
        uint32_t w = 0xFFFFFFFFu;
        uint32_t rem = len - off;
        uint32_t b0 = (rem > 0u) ? src[off + 0u] : 0xFFu;
        uint32_t b1 = (rem > 1u) ? src[off + 1u] : 0xFFu;
        uint32_t b2 = (rem > 2u) ? src[off + 2u] : 0xFFu;
        uint32_t b3 = (rem > 3u) ? src[off + 3u] : 0xFFu;
        w = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
        *(volatile uint32_t *)(dst_addr + off) = w;
        __asm__ volatile ("dsb");
        ram_flash_wait();
        if (FLASH->SR & 0x000000F0u) {
            FLASH->CR = (2u << 8);
            return 0;
        }
        off += 4u;
    }

    FLASH->CR = (2u << 8); /* Clear PG */
    return 1;
}

RAMFUNC static int ram_save_config_s9(uint32_t dst_addr, const ElrsConfig *cfg_copy, int need_erase) {
    uint32_t primask;
    __asm__ volatile ("mrs %0, primask" : "=r"(primask));
    __asm__ volatile ("cpsid i");

    IWDG_KR = 0xAAAAu;
    ram_flash_unlock();
    int ok = 1;
    if (need_erase) {
        ok = ram_flash_erase_sector(9u);
    }
    if (ok) {
        ok = ram_flash_write_words(dst_addr, (const uint8_t *)cfg_copy, sizeof(ElrsConfig));
    }
    ram_flash_lock();
    IWDG_KR = 0xAAAAu;

    if ((primask & 1u) == 0u) {
        __asm__ volatile ("cpsie i");
    }
    return ok;
}

/* ---- Config Load & Save ---- */
static void cfg_fill_hw_uid(uint8_t uid[6]) {
    /* Official ExpressLRS STM32 fallback UID from 96-bit STM32 factory UID (tx_main.cpp:1379) */
    uint32_t w0 = STM32_UID[0];
    uint32_t w1 = STM32_UID[1];
    uint32_t w2 = STM32_UID[2];
    uid[0] = (uint8_t)(w0);
    uid[1] = (uint8_t)(w0 >> 8);
    uid[2] = (uint8_t)(w1);
    uid[3] = (uint8_t)(w1 >> 8);
    uid[4] = (uint8_t)(w2);
    uid[5] = (uint8_t)(w2 >> 8);
    if ((uid[2] | uid[3] | uid[4] | uid[5]) == 0u) {
        uid[2] = 0x4Du; uid[3] = 0x42u; uid[4] = 0x03u; uid[5] = 0x56u;
    }
}

static void cfg_sanitize_switch_mode(ElrsConfig *cfg) {
    if (cfg->rate_idx >= ELRS_RATE_COUNT) cfg->rate_idx = ELRS_RATE_IDX_250;
    if (g_elrs_rates[cfg->rate_idx].payload_len == OTA4_PACKET_SIZE) {
        if (cfg->switch_mode > ELRS_SW_HYBRID_OR_16CH) {
            cfg->switch_mode = ELRS_SW_WIDE_OR_8CH;
        }
    } else if (cfg->switch_mode > ELRS_SW_12CH) {
        cfg->switch_mode = ELRS_SW_WIDE_OR_8CH;
    }
}

static void cfg_set_defaults(ElrsConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic       = ELRS_CFG_MAGIC;
    cfg->version     = ELRS_CFG_VERSION;
    cfg->rate_idx    = ELRS_RATE_IDX_250; /* 250Hz LoRa */
    cfg->tlm_ratio   = ELRS_TLM_STD;
    cfg->switch_mode = ELRS_SW_WIDE_OR_8CH;
    cfg->power_idx   = MAMBO_PWR_DEFAULT_IDX; /* 25 mW (-18 dBm, TBS factory floor) */
    cfg->model_match = 0u;
    cfg->has_phrase  = 0u;
    cfg->dyn_power   = 0u; /* Off by default; enable Dyn for fanless 500mW/1W bench protection */
    cfg->tx_antenna  = 0u; /* 0 = Internal foldable antenna (PE15 HIGH) */
    cfg_fill_hw_uid(cfg->uid);
}

#define CFG_S9_SLOTS (131072u / sizeof(ElrsConfig)) /* 2048 x 64 B append-only wear-leveled slots */

static int cfg_slot_is_erased(uint32_t addr) {
    const volatile uint32_t *p = (const volatile uint32_t *)addr;
    for (unsigned i = 0u; i < (sizeof(ElrsConfig) / 4u); i++) {
        if (p[i] != 0xFFFFFFFFu) return 0;
    }
    return 1;
}

void elrs_cfg_load(ElrsConfig *cfg) {
    ElrsConfig best;
    int found = 0;

    /* Scan append-only slots in Sector 9 and take the newest valid record */
    for (uint32_t i = 0u; i < CFG_S9_SLOTS; i++) {
        uint32_t addr = MAMBO_CFG_FLASH_BASE + i * (uint32_t)sizeof(ElrsConfig);
        const ElrsConfig *slot = (const ElrsConfig *)addr;
        if (slot->magic == 0xFFFFFFFFu) {
            if (cfg_slot_is_erased(addr)) break; /* Reached erased tail */
            continue;
        }
        if (slot->magic == ELRS_CFG_MAGIC && slot->version == ELRS_CFG_VERSION) {
            ElrsConfig tmp;
            memcpy(&tmp, slot, sizeof(tmp));
            uint32_t calc = ram_crc32((const uint8_t *)&tmp, (uint32_t)offsetof(ElrsConfig, crc32));
            if (calc == tmp.crc32 &&
                tmp.rate_idx < ELRS_RATE_COUNT &&
                tmp.tlm_ratio <= ELRS_TLM_RACE &&
                tmp.switch_mode <= ELRS_SW_12CH &&
                tmp.power_idx < MAMBO_PWR_COUNT &&
                tmp.dyn_power <= 1u &&
                tmp.tx_antenna <= 1u) {
                memcpy(&best, &tmp, sizeof(best));
                found = 1;
            }
        }
    }

    if (found) {
        cfg_sanitize_switch_mode(&best);
        if (best.has_phrase) {
            best.phrase[ELRS_PHRASE_MAX - 1u] = '\0';
            elrs_uid_from_phrase(best.phrase, best.uid);
        }
        memcpy(cfg, &best, sizeof(*cfg));
        return;
    }
    cfg_set_defaults(cfg);
}

/* Returns: 0 = fail, 1 = fast append-only write (~0.3 ms, zero erase), 2 = full Sector 9 erase + write */
int elrs_cfg_save(const ElrsConfig *cfg) {
    ElrsConfig copy;
    memcpy(&copy, cfg, sizeof(copy));
    cfg_sanitize_switch_mode(&copy);
    copy.magic   = ELRS_CFG_MAGIC;
    copy.version = ELRS_CFG_VERSION;
    copy.pad_end = 0u;
    copy.crc32   = ram_crc32((const uint8_t *)&copy, (uint32_t)offsetof(ElrsConfig, crc32));

    /* Find first fully erased (0xFF) 64 B slot -> ~0.3 ms write, ZERO sector erase! */
    for (uint32_t i = 0u; i < CFG_S9_SLOTS; i++) {
        uint32_t addr = MAMBO_CFG_FLASH_BASE + i * (uint32_t)sizeof(ElrsConfig);
        if (cfg_slot_is_erased(addr)) {
            return ram_save_config_s9(addr, &copy, 0) ? 1 : 0;
        }
    }
    /* All 2048 slots full: erase Sector 9 (with IWDG petting) and write slot 0 */
    return ram_save_config_s9(MAMBO_CFG_FLASH_BASE, &copy, 1) ? 2 : 0;
}

/* ---- ESP-12S Power (PA15) & UART4 (PA0/PA1, AF8, 500,000 baud) ---- */
void mambo_esp_power(int on) {
    RCC_AHB1ENR |= (1u << 0); /* GPIOAEN */
    (void)RCC_AHB1ENR;
    gpio_mode(GPIOA, 15u, 1u);
    gpio_speed(GPIOA, 15u, 1u);
    gpio_pupd(GPIOA, 15u, 0u);
    if (on) GPIOA->BSRR = (1u << 15u);
    else    GPIOA->BSRR = (1u << (15u + 16u));
}

/* Circular DMA1_Stream2 (Channel 4) RX ring buffer for UART4 @ 500,000 baud (matches radio.bin @ 0x080C42D0)
 * Eliminates ORE byte drops while FreedomTX / CoOS sleeps in 1 ms ticks, and works 100% inside .ramfunc! */
#define UART4_DMA_SZ 512u
static uint8_t  s_uart4_rx_dma[UART4_DMA_SZ];
static uint32_t s_uart4_rx_rd = 0u;
static uint32_t s_last_wifi_announce_ms = 0u;

void mambo_uart4_deinit(void) {
    UART4->CR3 = 0u;
    UART4->CR1 = 0u;
    DMA1_S2->CR &= ~1u;
    while (DMA1_S2->CR & 1u) { __asm__ volatile ("nop"); }
    DMA1_LIFCR = (0x3Du << 16);
    s_uart4_rx_rd = 0u;
}

void mambo_uart4_init(void) {
    RCC_AHB1ENR |= (1u << 0) | (1u << 21); /* GPIOAEN | DMA1EN */
    RCC_APB1ENR |= (1u << 19);             /* UART4EN */
    (void)RCC_APB1ENR;

    /* PA0 = UART4_TX, PA1 = UART4_RX (AF8, pull-up) */
    gpio_af(GPIOA, 0u, 8u); gpio_mode(GPIOA, 0u, 2u); gpio_speed(GPIOA, 0u, 3u); gpio_pupd(GPIOA, 0u, 1u);
    gpio_af(GPIOA, 1u, 8u); gpio_mode(GPIOA, 1u, 2u); gpio_speed(GPIOA, 1u, 3u); gpio_pupd(GPIOA, 1u, 1u);

    mambo_uart4_deinit();

    /* Configure DMA1_Stream2 Channel 4 (UART4_RX), 512 B circular ring, no IRQ needed */
    DMA1_S2->PAR  = (uint32_t)&UART4->DR;
    DMA1_S2->M0AR = (uint32_t)s_uart4_rx_dma;
    DMA1_S2->NDTR = UART4_DMA_SZ;
    DMA1_S2->FCR  = 0u;
    DMA1_S2->CR   = (4u << 25) | (1u << 10) | (1u << 8) | (1u << 0); /* CH4 | MINC | CIRC | EN */

    UART4->CR2 = 0u;
    /* PCLK1 = 42 MHz, 500,000 baud -> USARTDIV = 42e6 / (16 * 500000) = 5.25 -> BRR = 0x0054 */
    UART4->BRR = 0x0054u;
    UART4->CR3 = (1u << 6); /* DMAR: hardware DMA drains every RX byte */
    UART4->CR1 = (1u << 13) | (1u << 3) | (1u << 2); /* UE | TE | RE */
    s_last_wifi_announce_ms = 0u;
}

RAMFUNC void mambo_reboot_mode(int to_elrs) {
    RCC_APB1ENR |= (1u << 28); /* PWREN */
    (void)RCC_APB1ENR;
    PWR_CR |= (1u << 8);       /* DBP = 1 */
    RTC_BKP19R = to_elrs ? MAMBO_BKP_ELRS_MAGIC : 0u;
    __asm__ volatile ("dsb");
    SCB_AIRCR = 0x05FA0004u;   /* SYSRESETREQ */
    while (1) { __asm__ volatile ("nop"); }
}

/* ---- SRAM-Resident UART4 Frame I/O (100% Flash-independent!) ---- */
RAMFUNC static void ram_uart4_putc(uint8_t b) {
    while (!(UART4->SR & (1u << 7))) { /* TXE */ }
    UART4->DR = b;
}

RAMFUNC static void ram_uart4_flush_tx(void) {
    while (!(UART4->SR & (1u << 6))) { /* TC */ }
}

RAMFUNC static uint32_t ram_uart4_wr_pos(void) {
    uint32_t ndtr = DMA1_S2->NDTR & 0xFFFFu;
    return (UART4_DMA_SZ - ndtr) & (UART4_DMA_SZ - 1u);
}

RAMFUNC static int ram_uart4_getc_timeout(uint8_t *out, uint32_t timeout_us) {
    uint32_t t0 = TIM5->CNT;
    while (ram_uart4_wr_pos() == s_uart4_rx_rd) {
        IWDG_KR = 0xAAAAu;
        if (UART4->SR & 0x08u) {
            (void)UART4->DR; /* Clear ORE if ever triggered so DMA stays unblocked */
        }
        if ((uint32_t)(TIM5->CNT - t0) >= timeout_us) return 0;
    }
    *out = s_uart4_rx_dma[s_uart4_rx_rd];
    s_uart4_rx_rd = (s_uart4_rx_rd + 1u) & (UART4_DMA_SZ - 1u);
    return 1;
}

enum {
    OTA_PROTO_NATIVE   = 0u,
    OTA_PROTO_CRSF_MSP = 1u,
    OTA_PROTO_CRSF_CMD = 2u
};

#define OTA_INTERNAL_CRSF_PING 0xFEu

RAMFUNC static void ram_send_native_frame(uint8_t cmd, const uint8_t *pay, uint16_t len) {
    uint8_t hdr[3] = { cmd, (uint8_t)(len & 0xFFu), (uint8_t)(len >> 8) };
    uint32_t crc = 0xFFFFFFFFu;
    crc = ram_crc32_update(crc, hdr, 3u);
    if (len > 0u && pay) crc = ram_crc32_update(crc, pay, len);
    crc = ~crc;

    ram_uart4_putc(OTA_SYNC0);
    ram_uart4_putc(OTA_SYNC1);
    ram_uart4_putc(hdr[0]);
    ram_uart4_putc(hdr[1]);
    ram_uart4_putc(hdr[2]);
    for (uint16_t i = 0u; i < len; i++) ram_uart4_putc(pay[i]);
    ram_uart4_putc((uint8_t)(crc));
    ram_uart4_putc((uint8_t)(crc >> 8));
    ram_uart4_putc((uint8_t)(crc >> 16));
    ram_uart4_putc((uint8_t)(crc >> 24));
    ram_uart4_flush_tx();
}

RAMFUNC static void ram_send_reply(uint8_t proto, uint8_t peer, uint8_t status,
                                   const uint8_t *pay, uint16_t len) {
    if (proto == OTA_PROTO_NATIVE) {
        ram_send_native_frame(status, pay, len);
        return;
    }
    if (len > 54u) len = 54u;
    uint8_t frm[64];
    frm[0] = OTA_CRSF_SYNC;
    frm[1] = (uint8_t)(len + 6u);
    frm[2] = (proto == OTA_PROTO_CRSF_CMD) ? OTA_CRSF_TYPE_CMD : OTA_CRSF_TYPE_MSPR;
    frm[3] = peer;
    frm[4] = OTA_CRSF_ADDR_TX;
    frm[5] = OTA_CRSF_MAGIC;
    frm[6] = status;
    for (uint16_t i = 0u; i < len; i++) frm[7u + i] = pay[i];
    frm[7u + len] = ram_crsf_crc8(&frm[2], (uint32_t)len + 5u);
    for (uint16_t i = 0u; i < (uint16_t)(len + 8u); i++) ram_uart4_putc(frm[i]);
    ram_uart4_flush_tx();
}

/* Normal-Flash CRSF 0x29 Device Info reply on UART4 (only called before OTA erase) */
static void send_uart4_device_info(uint8_t dest) {
    static const char kName[] = "Mambo ELRS OTA";
    uint8_t frm[48];
    uint32_t n = 2u;
    frm[0] = OTA_CRSF_SYNC;
    frm[n++] = OTA_CRSF_TYPE_INFO;
    frm[n++] = dest;
    frm[n++] = OTA_CRSF_ADDR_TX;
    for (uint32_t i = 0u; i < sizeof(kName); i++) frm[n++] = (uint8_t)kName[i];
    frm[n++] = 'E'; frm[n++] = 'L'; frm[n++] = 'R'; frm[n++] = 'S';
    frm[n++] = 0u;  frm[n++] = 0u;  frm[n++] = 0u;  frm[n++] = 1u;
    frm[n++] = 0u;  frm[n++] = 3u;  frm[n++] = 5u;  frm[n++] = 6u;
    frm[n++] = 0u;  frm[n++] = 0u;
    frm[1] = (uint8_t)((n - 2u) + 1u);
    frm[n] = ram_crsf_crc8(&frm[2], n - 2u);
    n++;
    for (uint32_t i = 0u; i < n; i++) ram_uart4_putc(frm[i]);
    ram_uart4_flush_tx();
}

/* Shared SRAM chunk buffer for OTA (1024 B data + 16 B header/guard = 1040 B) */
static uint8_t s_ota_buf[1040];

RAMFUNC static int ram_recv_any_frame(uint8_t *proto_out, uint8_t *peer_out,
                                      uint8_t *cmd_out, uint8_t *pay_buf, uint16_t max_len,
                                      uint16_t *len_out, uint32_t timeout_us) {
    uint32_t t0 = TIM5->CNT;
    while ((uint32_t)(TIM5->CNT - t0) < timeout_us) {
        uint8_t b = 0u;
        if (!ram_uart4_getc_timeout(&b, 5000u)) continue;

        if (b == OTA_SYNC0) {
            uint8_t b2 = 0u;
            if (!ram_uart4_getc_timeout(&b2, 20000u) || b2 != OTA_SYNC1) continue;
            uint8_t hdr[3];
            int ok = 1;
            for (int i = 0; i < 3; i++) {
                if (!ram_uart4_getc_timeout(&hdr[i], 30000u)) { ok = 0; break; }
            }
            if (!ok) continue;
            uint16_t len = (uint16_t)((uint16_t)hdr[1] | ((uint16_t)hdr[2] << 8));
            if (len > max_len) continue;
            for (uint16_t i = 0u; i < len; i++) {
                if (!ram_uart4_getc_timeout(&pay_buf[i], 30000u)) { ok = 0; break; }
            }
            if (!ok) continue;
            uint8_t crc_b[4];
            for (int i = 0; i < 4; i++) {
                if (!ram_uart4_getc_timeout(&crc_b[i], 30000u)) { ok = 0; break; }
            }
            if (!ok) continue;
            uint32_t rx_crc = (uint32_t)crc_b[0]
                            | ((uint32_t)crc_b[1] << 8)
                            | ((uint32_t)crc_b[2] << 16)
                            | ((uint32_t)crc_b[3] << 24);
            uint32_t calc = 0xFFFFFFFFu;
            calc = ram_crc32_update(calc, hdr, 3u);
            if (len > 0u) calc = ram_crc32_update(calc, pay_buf, len);
            calc = ~calc;
            if (calc != rx_crc) continue;

            *proto_out = OTA_PROTO_NATIVE;
            *peer_out  = 0u;
            *cmd_out   = hdr[0];
            *len_out   = len;
            return 1;
        } else if (b == 0xC8u || b == 0xEEu || b == 0xEAu || b == 0xECu) {
            uint8_t flen = 0u;
            if (!ram_uart4_getc_timeout(&flen, 10000u)) continue;
            if (flen < 4u || flen > 62u) continue;
            uint8_t cbuf[64];
            int ok = 1;
            for (uint8_t i = 0u; i < flen; i++) {
                if (!ram_uart4_getc_timeout(&cbuf[i], 20000u)) { ok = 0; break; }
            }
            if (!ok) continue;
            if (ram_crsf_crc8(cbuf, (uint32_t)(flen - 1u)) != cbuf[flen - 1u]) continue;

            uint8_t ftype = cbuf[0];
            uint8_t fdest = cbuf[1];
            uint8_t forig = cbuf[2];
            if (ftype == OTA_CRSF_TYPE_PING && (fdest == 0x00u || fdest == OTA_CRSF_ADDR_TX)) {
                *proto_out = OTA_PROTO_CRSF_MSP;
                *peer_out  = forig;
                *cmd_out   = OTA_INTERNAL_CRSF_PING;
                *len_out   = 0u;
                return 1;
            }
            if ((ftype == OTA_CRSF_TYPE_MSPW || ftype == OTA_CRSF_TYPE_MSPQ || ftype == OTA_CRSF_TYPE_CMD) &&
                fdest == OTA_CRSF_ADDR_TX && flen >= 6u && cbuf[3] == OTA_CRSF_MAGIC) {
                uint16_t plen = (uint16_t)(flen - 6u);
                if (plen <= max_len) {
                    for (uint16_t i = 0u; i < plen; i++) pay_buf[i] = cbuf[5u + i];
                    *proto_out = (ftype == OTA_CRSF_TYPE_CMD) ? OTA_PROTO_CRSF_CMD : OTA_PROTO_CRSF_MSP;
                    *peer_out  = forig;
                    *cmd_out   = cbuf[4];
                    *len_out   = plen;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* ---- SRAM-Resident Sector 11 Streaming Self-Flasher (NEVER calls Flash!) ----
 * Enters ONLY after OTA_CMD_OTA_BEGIN passes size & magic checks.
 * Erases Sector 11 ONLY after Chunk 0 passes header check (SP=0x20020000, Entry=0x080E0021, "ELRS").
 * Supports BOTH native 0xAA 0x55 frames AND stock Mambo WiFi CRSF 0x7C/0x32 frames!
 */
RAMFUNC static void ram_ota_session(uint32_t total_size, uint32_t expected_crc32,
                                    uint8_t proto, uint8_t peer) {
    __asm__ volatile ("cpsid i"); /* Lock interrupts during Sector 11 streaming & flash */

    uint8_t ack[2] = { OTA_CMD_OTA_BEGIN, 0u };
    ram_send_reply(proto, peer, OTA_RSP_ACK, ack, 2u);

    int erased = 0;
    uint32_t written = 0u;

    while (1) {
        uint8_t rx_proto = proto;
        uint8_t rx_peer  = peer;
        uint8_t cmd = 0u;
        uint16_t len = 0u;
        if (!ram_recv_any_frame(&rx_proto, &rx_peer, &cmd, s_ota_buf,
                                (uint16_t)sizeof(s_ota_buf), &len, 5000000u)) {
            if (!erased) {
                /* Safe timeout before erase: re-enable IRQs and return to WiFi wait */
                __asm__ volatile ("cpsie i");
                return;
            }
            /* After erase: keep waiting (or reboot cleanly if host aborted) */
            uint8_t err[2] = { 0xFFu, 1u };
            ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
            continue;
        }

        if (cmd == OTA_INTERNAL_CRSF_PING) continue; /* Ignore stray 0x28 pings during flash */
        proto = rx_proto;
        peer  = rx_peer;

        /* Allow client reconnect/recovery even after Sector 11 erase (A4 fix) */
        if (cmd == OTA_CMD_PING) {
            uint8_t rsp[48];
            memset(rsp, 0, sizeof(rsp));
            rsp[0]  = OTA_CMD_PING;
            rsp[1]  = 3u; rsp[2] = 5u; rsp[3] = 6u;
            rsp[14] = 128u;
            rsp[15] = 0x80u; /* bit 7 = SRAM OTA Recovery mode active */
            ram_send_reply(proto, peer, OTA_RSP_ACK, rsp, 48u);
            continue;
        }

        if (cmd == OTA_CMD_OTA_BEGIN && len == 12u) {
            uint32_t magic = (uint32_t)s_ota_buf[0] | ((uint32_t)s_ota_buf[1]<<8) | ((uint32_t)s_ota_buf[2]<<16) | ((uint32_t)s_ota_buf[3]<<24);
            uint32_t tsize = (uint32_t)s_ota_buf[4] | ((uint32_t)s_ota_buf[5]<<8) | ((uint32_t)s_ota_buf[6]<<16) | ((uint32_t)s_ota_buf[7]<<24);
            uint32_t tcrc  = (uint32_t)s_ota_buf[8] | ((uint32_t)s_ota_buf[9]<<8) | ((uint32_t)s_ota_buf[10]<<16)| ((uint32_t)s_ota_buf[11]<<24);
            if (magic != 0x53524C45u || tsize < 64u || tsize > MAMBO_ELRS_FLASH_SIZE) {
                uint8_t err[2] = { OTA_CMD_OTA_BEGIN, 1u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }
            /* Restart cleanly from offset 0 (re-erases Sector 11 upon valid Chunk 0) */
            ram_flash_lock();
            total_size     = tsize;
            expected_crc32 = tcrc;
            erased         = 0;
            written        = 0u;
            uint8_t ok_b[2] = { OTA_CMD_OTA_BEGIN, 0u };
            ram_send_reply(proto, peer, OTA_RSP_ACK, ok_b, 2u);
            continue;
        }

        if (cmd == OTA_CMD_OTA_CHUNK && len > 4u) {
            uint32_t off = (uint32_t)s_ota_buf[0]
                         | ((uint32_t)s_ota_buf[1] << 8)
                         | ((uint32_t)s_ota_buf[2] << 16)
                         | ((uint32_t)s_ota_buf[3] << 24);
            uint32_t dlen = (uint32_t)(len - 4u);
            const uint8_t *chunk = &s_ota_buf[4];

            if ((off & 3u) != 0u || dlen == 0u || dlen > 1024u || (off + dlen) > total_size ||
                ((off + dlen) < total_size && (dlen & 3u) != 0u)) {
                uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 2u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }

            if (!erased) {
                /* Must receive valid Chunk 0 header BEFORE erasing Sector 11! */
                if (off != 0u || dlen < 16u) {
                    uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 3u };
                    ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                    continue;
                }
                uint32_t hdr_sp    = (uint32_t)chunk[0] | ((uint32_t)chunk[1]<<8) | ((uint32_t)chunk[2]<<16) | ((uint32_t)chunk[3]<<24);
                uint32_t hdr_entry = (uint32_t)chunk[4] | ((uint32_t)chunk[5]<<8) | ((uint32_t)chunk[6]<<16) | ((uint32_t)chunk[7]<<24);
                uint32_t hdr_magic = (uint32_t)chunk[8] | ((uint32_t)chunk[9]<<8) | ((uint32_t)chunk[10]<<16)| ((uint32_t)chunk[11]<<24);
                if (hdr_sp != MAMBO_RADIO_SRAM_TOP || hdr_entry != (MAMBO_ELRS_FLASH_BASE + 0x21u) || hdr_magic != 0x53524C45u) {
                    uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 4u };
                    ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                    __asm__ volatile ("cpsie i");
                    return;
                }
                ram_flash_unlock();
                if (!ram_flash_erase_sector((uint32_t)MAMBO_ELRS_SECTOR)) {
                    ram_flash_lock();
                    uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 5u };
                    ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                    mambo_reboot_mode(0); /* Safe fallback to TBS */
                }
                erased = 1;
                written = 0u;
            }

            /* Reject out-of-order forward gaps AND partial overlaps (STMF4 Flash double-write unsafe) */
            if (off > written || (off < written && (off + dlen) > written)) {
                uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 3u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }

            /* Idempotent retry handling: if chunk already matches Flash, ACK without rewriting */
            if ((off + dlen) <= written) {
                if (memcmp((const void *)(MAMBO_ELRS_FLASH_BASE + off), chunk, dlen) == 0) {
                    uint8_t ok_p[5] = {
                        OTA_CMD_OTA_CHUNK,
                        (uint8_t)(off), (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24)
                    };
                    ram_send_reply(proto, peer, OTA_RSP_ACK, ok_p, 5u);
                } else {
                    uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 9u };
                    ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                }
                continue;
            }

            if (!ram_flash_write_words(MAMBO_ELRS_FLASH_BASE + off, chunk, dlen)) {
                uint8_t err[2] = { OTA_CMD_OTA_CHUNK, 6u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }
            if (off + dlen > written) written = off + dlen;
            uint8_t ok_p[5] = {
                OTA_CMD_OTA_CHUNK,
                (uint8_t)(off), (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24)
            };
            ram_send_reply(proto, peer, OTA_RSP_ACK, ok_p, 5u);

        } else if (cmd == OTA_CMD_OTA_FINISH) {
            if (!erased || written < total_size) {
                uint8_t err[2] = { OTA_CMD_OTA_FINISH, 7u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }
            ram_flash_lock();
            uint32_t verify_crc = ram_crc32((const uint8_t *)MAMBO_ELRS_FLASH_BASE, total_size);
            if (verify_crc != expected_crc32) {
                uint8_t err[2] = { OTA_CMD_OTA_FINISH, 8u };
                ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
                continue;
            }
            uint8_t ok_p[2] = { OTA_CMD_OTA_FINISH, 0u };
            ram_send_reply(proto, peer, OTA_RSP_ACK, ok_p, 2u);
            /* Brief delay so ESP-12S forwards ACK over WiFi before STM32 resets */
            uint32_t t0 = TIM5->CNT;
            while ((uint32_t)(TIM5->CNT - t0) < 100000u) { IWDG_KR = 0xAAAAu; __asm__ volatile ("nop"); }
            mambo_reboot_mode(1); /* Boot straight into newly flashed ELRS! */
        } else if (cmd == OTA_CMD_REBOOT_TBS) {
            uint8_t ok[2] = { OTA_CMD_REBOOT_TBS, 0u };
            ram_flash_lock();
            ram_send_reply(proto, peer, OTA_RSP_ACK, ok, 2u);
            uint32_t t0 = TIM5->CNT;
            while ((uint32_t)(TIM5->CNT - t0) < 50000u) { IWDG_KR = 0xAAAAu; __asm__ volatile ("nop"); }
            mambo_reboot_mode(0);
        }
    }
}

/* Non-blocking poll while sitting in WiFi Update Mode (FreedomTX stays responsive!) */
int mambo_wifi_ota_poll(ElrsConfig *cfg) {
    /* Periodically announce CRSF 0x29 Device Info (orig=0xEE, dest=0x00) every 2 s
     * so stock Mambo WiFi's crsf_router dynamically binds 0xEE -> UART4! */
    uint32_t now_ms = TIM5->CNT / 1000u;
    if (s_last_wifi_announce_ms == 0u || (uint32_t)(now_ms - s_last_wifi_announce_ms) >= 2000u) {
        s_last_wifi_announce_ms = now_ms ? now_ms : 1u;
        send_uart4_device_info(0x00u);
    }

    if (ram_uart4_wr_pos() == s_uart4_rx_rd) {
        if (UART4->SR & 0x08u) (void)UART4->DR;
        return 0;
    }

    uint8_t proto = 0u;
    uint8_t peer  = 0u;
    uint8_t cmd   = 0u;
    uint16_t len  = 0u;
    if (!ram_recv_any_frame(&proto, &peer, &cmd, s_ota_buf,
                            (uint16_t)sizeof(s_ota_buf), &len, 20000u)) {
        return 0;
    }

    if (cmd == OTA_INTERNAL_CRSF_PING) {
        send_uart4_device_info(peer);
        return 0;
    }

    if (cmd == OTA_CMD_PING) {
        /* Reply: [cmd, ver_maj, ver_min, ver_pat, uid[6], rate, tlm, sw, pwr, max_kb, flags, phrase[32]]
         * flags: bit0=has_phrase, bit1=dyn_power, bit2=model_match, bit3=tx_antenna, bit7=ota_recovery */
        uint8_t rsp[48];
        memset(rsp, 0, sizeof(rsp));
        rsp[0] = OTA_CMD_PING;
        rsp[1] = 3u; rsp[2] = 5u; rsp[3] = 6u;
        memcpy(&rsp[4], cfg->uid, 6u);
        rsp[10] = cfg->rate_idx;
        rsp[11] = cfg->tlm_ratio;
        rsp[12] = cfg->switch_mode;
        rsp[13] = cfg->power_idx;
        rsp[14] = 128u; /* Sector 11 max KB */
        rsp[15] = (uint8_t)((cfg->has_phrase & 1u)
                          | ((cfg->dyn_power & 1u) << 1)
                          | ((cfg->model_match & 1u) << 2)
                          | ((cfg->tx_antenna & 1u) << 3));
        memcpy(&rsp[16], cfg->phrase, ELRS_PHRASE_MAX);
        ram_send_reply(proto, peer, OTA_RSP_ACK, rsp, 48u);
        return 0;
    }

    if (cmd == OTA_CMD_SET_CFG && len >= 5u) {
        /* Payload: [rate, tlm, sw_flags, pwr_flags, phrase_len, phrase...]
         * sw_flags : bits 0..1 = switch_mode, bit4=set model_match (bit5=val), bit6=set tx_antenna (bit7=val)
         * pwr_flags: bits 0..3 = power_idx (0..6), bit7=set dyn_power (bit6=val)
         * phrase_len: 0=keep, 1..31=set phrase, 0xFF=clear phrase & restore STM32 hardware UID */
        if (s_ota_buf[0] < ELRS_RATE_COUNT) cfg->rate_idx    = s_ota_buf[0];
        if (s_ota_buf[1] <= ELRS_TLM_RACE)  cfg->tlm_ratio   = s_ota_buf[1];
        uint8_t sw_raw = s_ota_buf[2];
        if ((sw_raw & 0x03u) <= ELRS_SW_12CH) cfg->switch_mode = (uint8_t)(sw_raw & 0x03u);
        if (sw_raw & 0x10u) cfg->model_match = (sw_raw & 0x20u) ? 1u : 0u;
        if (sw_raw & 0x40u) cfg->tx_antenna  = (sw_raw & 0x80u) ? 1u : 0u;
        uint8_t pwr_raw = s_ota_buf[3];
        if ((pwr_raw & 0x0Fu) < MAMBO_PWR_COUNT) cfg->power_idx = (uint8_t)(pwr_raw & 0x0Fu);
        if (pwr_raw & 0x80u) cfg->dyn_power = (pwr_raw & 0x40u) ? 1u : 0u;
        cfg_sanitize_switch_mode(cfg); /* A2 fix: never allow 12ch on OTA4 rates */

        uint8_t plen = s_ota_buf[4];
        if (plen == 0xFFu) {
            memset(cfg->phrase, 0, ELRS_PHRASE_MAX);
            cfg->has_phrase = 0u;
            cfg_fill_hw_uid(cfg->uid);
        } else if (plen > 0u && (uint16_t)(5u + plen) <= len) {
            if (plen >= ELRS_PHRASE_MAX) plen = ELRS_PHRASE_MAX - 1u;
            memset(cfg->phrase, 0, ELRS_PHRASE_MAX);
            memcpy(cfg->phrase, &s_ota_buf[5], plen);
            cfg->has_phrase = 1u;
            elrs_uid_from_phrase(cfg->phrase, cfg->uid);
        }
        int saved = elrs_cfg_save(cfg);
        uint8_t rsp[8];
        rsp[0] = OTA_CMD_SET_CFG;
        rsp[1] = saved ? 0u : 1u;
        memcpy(&rsp[2], cfg->uid, 6u);
        ram_send_reply(proto, peer, saved ? OTA_RSP_ACK : OTA_RSP_NACK, rsp, 8u);
        return 1;
    }

    if (cmd == OTA_CMD_OTA_BEGIN && len == 12u) {
        /* Payload: [magic("ELRS"):4][total_size:4][expected_crc32:4] */
        uint32_t magic = (uint32_t)s_ota_buf[0] | ((uint32_t)s_ota_buf[1]<<8) | ((uint32_t)s_ota_buf[2]<<16) | ((uint32_t)s_ota_buf[3]<<24);
        uint32_t tsize = (uint32_t)s_ota_buf[4] | ((uint32_t)s_ota_buf[5]<<8) | ((uint32_t)s_ota_buf[6]<<16) | ((uint32_t)s_ota_buf[7]<<24);
        uint32_t tcrc  = (uint32_t)s_ota_buf[8] | ((uint32_t)s_ota_buf[9]<<8) | ((uint32_t)s_ota_buf[10]<<16)| ((uint32_t)s_ota_buf[11]<<24);
        if (magic != 0x53524C45u || tsize < 64u || tsize > MAMBO_ELRS_FLASH_SIZE) {
            uint8_t err[2] = { OTA_CMD_OTA_BEGIN, 1u };
            ram_send_reply(proto, peer, OTA_RSP_NACK, err, 2u);
            return 0;
        }
        ram_ota_session(tsize, tcrc, proto, peer);
        return 0;
    }

    if (cmd == OTA_CMD_REBOOT_TBS) {
        uint8_t ok[2] = { OTA_CMD_REBOOT_TBS, 0u };
        ram_send_reply(proto, peer, OTA_RSP_ACK, ok, 2u);
        mambo_delay_us(50000u);
        mambo_reboot_mode(0);
    }

    if (cmd == OTA_CMD_REBOOT_ELRS) {
        uint8_t ok[2] = { OTA_CMD_REBOOT_ELRS, 0u };
        ram_send_reply(proto, peer, OTA_RSP_ACK, ok, 2u);
        mambo_delay_us(50000u);
        mambo_reboot_mode(1);
    }

    return 0;
}
