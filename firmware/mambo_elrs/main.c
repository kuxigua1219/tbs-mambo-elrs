/* TBS Mambo Internal ExpressLRS 3.5.6 TX Firmware (Sector 11 @ 0x080E0000)
 *
 * Co-resident with unmodified FreedomTX 1.3.0 & unmodified stock Mambo Tracer (Sector 10).
 * Hardware verified on real STM32F407VGT6 + SX1281 (0xA9B7) + SKY65383-11 + ESP-12S.
 */
#include <stdint.h>
#include <stddef.h>
#include "mambo_regs.h"
#include "elrs_proto.h"
#include "sx1281_mambo.h"
#include "mambo_gimbal.h"
#include "flash_ota.h"

/* ---- Linker Symbols ---- */
extern uint32_t _siramfunc, _sramfunc, _eramfunc;
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;

void elrs_entry(void);
void elrs_main(void);

/* ---- 32-byte Sector 11 Header @ 0x080E0000 ---- */
__attribute__((section(".header"), used))
const uint32_t g_header[8] = {
    MAMBO_RADIO_SRAM_TOP,           /* +0x00: Initial SP (0x20020000) */
    MAMBO_ELRS_FLASH_BASE + 0x21u,  /* +0x04: Thumb entry (0x080E0021) */
    0x53524C45u,                    /* +0x08: Magic "ELRS" */
    0x00030506u,                    /* +0x0C: Version 3.5.6 */
    0u, 0u, 0u, 0u
};

/* ---- Naked Entry @ 0x080E0020 (copies .ramfunc + .data, zeroes .bss) ---- */
__attribute__((naked, section(".entry")))
void elrs_entry(void) {
    __asm__ volatile (
        "ldr sp, =0x20020000\n"
        "cpsid i\n"
        /* Copy .ramfunc to SRAM */
        "ldr r0, =_sramfunc\n"
        "ldr r1, =_eramfunc\n"
        "ldr r2, =_siramfunc\n"
        "1:\n"
        "cmp r0, r1\n"
        "bhs 2f\n"
        "ldr r3, [r2], #4\n"
        "str r3, [r0], #4\n"
        "b 1b\n"
        /* Copy .data to SRAM */
        "2:\n"
        "ldr r0, =_sdata\n"
        "ldr r1, =_edata\n"
        "ldr r2, =_sidata\n"
        "3:\n"
        "cmp r0, r1\n"
        "bhs 4f\n"
        "ldr r3, [r2], #4\n"
        "str r3, [r0], #4\n"
        "b 3b\n"
        /* Zero .bss */
        "4:\n"
        "ldr r0, =_sbss\n"
        "ldr r1, =_ebss\n"
        "movs r3, #0\n"
        "5:\n"
        "cmp r0, r1\n"
        "bhs 6f\n"
        "str r3, [r0], #4\n"
        "b 5b\n"
        "6:\n"
        "cpsie i\n"
        "bl elrs_main\n"
        "7:\n"
        "b 7b\n"
    );
}

/* ---- Runtime State ---- */
enum {
    TLM_PHASE_TX          = 0u,
    TLM_PHASE_PRE_RX_GAP  = 1u,
    TLM_PHASE_EXPECT_TLM  = 2u
};

typedef struct __attribute__((packed)) {
    uint8_t uplink_rssi_1;
    uint8_t uplink_rssi_2;
    uint8_t uplink_lq;
    int8_t  uplink_snr;
    uint8_t active_antenna;
    uint8_t rf_mode;
    uint8_t uplink_tx_power;
    uint8_t downlink_rssi_1;
    uint8_t downlink_lq;
    int8_t  downlink_snr;
} CrsfLinkStats;

static ElrsConfig           g_cfg;
static ElrsFhss             g_fhss;
static ElrsCrc2             g_crc;
static ElrsStubbornSender   g_msp_sender;
static ElrsStubbornReceiver g_tlm_recv;
static ElrsLqCalc           g_lq;
static CrsfLinkStats        g_link_stats;

static const ElrsRateEntry *g_rate = &g_elrs_rates[ELRS_RATE_IDX_250];
static volatile uint32_t    g_ch_crsf[16];
static volatile uint8_t     g_ota_nonce = 0u;
static uint16_t             g_crc_init  = 0u;
static volatile uint8_t     g_tlm_denom = 64u;
static volatile uint8_t     g_tlm_phase = TLM_PHASE_TX;
static volatile uint8_t     g_busy_tx   = 0u;
static volatile uint8_t     g_in_binding = 0u;
static volatile uint8_t     g_wifi_mode  = 0u;
static volatile uint8_t     g_connected  = 0u;
static volatile uint8_t     g_model_match_ok = 1u;
static volatile uint8_t     g_model_id   = 0u;
static volatile uint8_t     g_sync_spam  = 0u;
static volatile uint8_t     g_sync_spam_after = 0u;
static volatile uint8_t     g_sync_slot  = 0u;
static volatile uint8_t     g_next_msp   = 0u;
static volatile uint8_t     g_hyb_sw_idx = 0u;
static volatile uint8_t     g_full_hi_aux = 0u;
static volatile uint16_t    g_bind_sent  = 0u;
static volatile uint32_t    g_last_tlm_ms = 0u;
static volatile uint32_t    g_last_sync_ms = 0u;
static volatile uint32_t    g_tx_pkts    = 0u;
static volatile uint32_t    g_rx_pkts    = 0u;
static volatile uint8_t     g_rf_reconfig_req = 0u;
static volatile uint8_t     g_cfg_save_req    = 0u;
static volatile uint8_t     g_bind_req        = 0u;
static volatile uint8_t     g_rx_wifi_req     = 0u;
static uint32_t             g_rx_wifi_msg_ms  = 0u;

/* General 65-byte Uplink CRSF/MSP Queue (Bind, Model Match, RX WiFi, Other Devices, BF Lua) */
#define MSP_Q_SLOTS 4u
static uint8_t  g_msp_q_data[MSP_Q_SLOTS][ELRS_MSP_BUF_MAX];
static uint8_t  g_msp_q_len[MSP_Q_SLOTS];
static uint8_t  g_msp_q_head = 0u;
static uint8_t  g_msp_q_tail = 0u;
static uint8_t  g_msp_active_buf[ELRS_MSP_BUF_MAX];
static uint32_t g_msp_start_ms = 0u;

/* Temporary Telemetry Boost (1:2) while sending uplink MSP/RX config (tx_main.cpp syncTelemBoostState) */
enum { TLM_BOOST_IDLE = 0u, TLM_BOOST_REQ = 1u, TLM_BOOST_ACTIVE = 2u };
static volatile uint8_t  g_tlm_boost_state = TLM_BOOST_IDLE;
static uint32_t          g_tlm_boost_end_ms = 0u;

/* Race mode safe transition (A6 fix: send 2 confirming SYNCs before dropping g_tlm_denom to 1) */
static volatile uint8_t  g_race_sync_left = 0u;
static uint8_t           g_last_armed     = 0u;

/* DVDA channel snapshot (locks RC values across repeated num_sends packets) */
static uint32_t g_dvda_ch_snap[16];

/* CRSF 0x3A Handset Sync timing state */
static uint8_t  g_tlm_crsf_buf[64];
static uint32_t g_last_linkstats_ms = 0u;
static uint32_t g_last_crsf_rc_ms   = 0u;
static volatile uint32_t g_last_crsf_rc_us = 0u;
static volatile uint32_t g_last_otx_sync_ms  = 0u;
static volatile int32_t  g_otx_offset_10     = 0;
static volatile uint32_t g_otx_win           = 0u;

static void handset_sync_on_tx(void);

/* Dynamic Power controller state (official ExpressLRS 3.5.6 dynpower.cpp + common.cpp) */
#define DYNPWR_SNR_NONE 127
static const int8_t s_rate_sens_dbm[ELRS_RATE_COUNT] = {
    -104, -104, -104, -104, -105, -105, -108, -112, -112, -115
};
/* Official SX1280 SNR thresholds in 0.25 dB units (SNR_SCALE(x) = x * 4) */
static const int8_t s_rate_snr_up[ELRS_RATE_COUNT] = {
    DYNPWR_SNR_NONE, DYNPWR_SNR_NONE, DYNPWR_SNR_NONE, DYNPWR_SNR_NONE,
    20, 20, 12, 0, 0, -4
};
static const int8_t s_rate_snr_dn[ELRS_RATE_COUNT] = {
    DYNPWR_SNR_NONE, DYNPWR_SNR_NONE, DYNPWR_SNR_NONE, DYNPWR_SNR_NONE,
    38, 38, 38, 34, 34, 26
};
static const char *const s_pwr_short[MAMBO_PWR_COUNT] = {
    "10m", "25m", "50m", "100m", "250m", "500m", "1W"
};
enum { DYN_EVT_NONE = 0u, DYN_EVT_TLM = 1u, DYN_EVT_MISSED = 2u };
static uint8_t           g_dyn_pwr_idx     = MAMBO_PWR_DEFAULT_IDX;
static volatile uint8_t  g_dyn_evt         = DYN_EVT_NONE;
static volatile int8_t   g_ul_rssi_dbm     = -120;
static volatile int8_t   g_ul_snr_scaled   = 0;
static uint32_t          g_dyn_lq_mavg     = 100u << 16;
static int32_t           g_dyn_rssi_sum    = 0;
static uint8_t           g_dyn_rssi_cnt    = 0u;
static uint32_t          g_dyn_last_tlm_ms = 0u;

/* Menu rate display order (50Hz..F1000 matching ELRS Lua) -> g_elrs_rates index */
static const uint8_t s_menu_to_rate[ELRS_RATE_COUNT] = { 9u, 8u, 7u, 6u, 5u, 4u, 3u, 2u, 1u, 0u };
static uint8_t rate_to_menu(uint8_t rate_idx) {
    for (uint8_t i = 0u; i < ELRS_RATE_COUNT; i++) {
        if (s_menu_to_rate[i] == rate_idx) return i;
    }
    return 3u; /* 250Hz */
}

/* ---- Microsecond / Millisecond Clock (TIM5 @ 1 MHz) ---- */
static void tim5_init(void) {
    RCC_APB1ENR |= (1u << 3); /* TIM5EN */
    (void)RCC_APB1ENR;
    TIM5->CR1 = 0u;
    TIM5->PSC = 83u; /* 84 MHz / 84 = 1 MHz */
    TIM5->ARR = 0xFFFFFFFFu;
    TIM5->EGR = 1u;
    TIM5->CR1 = 1u;
}

static inline uint32_t millis(void) {
    return TIM5->CNT / 1000u;
}

/* ---- RF IRQ Control (TIM13 @ 1 MHz + EXTI11 on PE11 DIO1) ---- */
static void rf_irqs_disable(void) {
    TIM13->CR1 &= ~1u;
    TIM13->DIER &= ~1u;
    EXTI->IMR  &= ~(1u << 11u);
    NVIC_ICER1 = (1u << (IRQ_TIM8_UP_TIM13 - 32u)) | (1u << (IRQ_EXTI15_10 - 32u));
    __asm__ volatile ("dsb");
    __asm__ volatile ("isb");
}

static void rf_irqs_enable(uint16_t interval_us) {
    /* Enable TIM13 (APB1 bit 7) + SYSCFG (APB2 bit 14) */
    RCC_APB1ENR |= (1u << 7);
    RCC_APB2ENR |= (1u << 14);
    (void)RCC_APB2ENR;

    /* Route PE11 (port E = 4) to EXTI11, rising edge trigger */
    SYSCFG->EXTICR[2] = (SYSCFG->EXTICR[2] & ~(0xFu << 12)) | (4u << 12);
    EXTI->RTSR |=  (1u << 11u);
    EXTI->FTSR &= ~(1u << 11u);
    EXTI->PR    =  (1u << 11u);
    EXTI->IMR  |=  (1u << 11u);

    /* Configure TIM13 @ 1 MHz (APB1 timer = 84 MHz -> PSC=83) */
    TIM13->CR1  = 0u;
    TIM13->PSC  = 83u;
    TIM13->ARR  = (uint32_t)(interval_us - 1u);
    TIM13->CNT  = 0u;
    TIM13->EGR  = 1u;
    TIM13->SR   = 0u;
    TIM13->DIER = 1u; /* UIE */

    /* Same NVIC priority (0x50) so EXTI11 and TIM13 NEVER preempt each other! */
    NVIC_IPR[IRQ_EXTI15_10]     = 0x50u;
    NVIC_IPR[IRQ_TIM8_UP_TIM13] = 0x50u;
    NVIC_ICPR1 = (1u << (IRQ_TIM8_UP_TIM13 - 32u)) | (1u << (IRQ_EXTI15_10 - 32u));
    NVIC_ISER1 = (1u << (IRQ_TIM8_UP_TIM13 - 32u)) | (1u << (IRQ_EXTI15_10 - 32u));

    TIM13->CR1  = 1u; /* CEN */
}

/* ---- Refresh 16 RC Channels Directly from FreedomTX CCMRAM (+0x374) ---- */
static void sample_freedomtx_channels(void) {
    /* If host hasn't sent CRSF 0x16 recently, read FreedomTX live mixed channels at 0x10000374 */
    uint32_t now = millis();
    if (g_last_crsf_rc_ms == 0u || (uint32_t)(now - g_last_crsf_rc_ms) > 50u) {
        for (unsigned i = 0u; i < 16u; i++) {
            g_ch_crsf[i] = elrs_opentx_to_crsf(SHARED->channel_outputs[i]);
        }
    }
}

static uint8_t is_armed(void) {
    /* Standard ELRS AUX1 (CH5, index 4) > 1500us */
    return (g_ch_crsf[4] > CRSF_CH_MID) ? 1u : 0u;
}

static uint8_t compute_effective_tlm_ratio(void) {
    uint8_t cfg_tlm = g_cfg.tlm_ratio;
    uint8_t eff = g_rate->default_tlm;
    if (cfg_tlm == ELRS_TLM_RACE) {
        eff = is_armed() ? ELRS_TLM_OFF : g_rate->default_tlm;
    } else if (cfg_tlm != ELRS_TLM_STD) {
        eff = cfg_tlm;
    }
    /* Temporary telemetry boost while sending uplink MSP/RX config when disarmed
     * (matches official tx_main.cpp:287-299: 1:8 for OTA4 Wide when configured <=1:8/Race,
     * else 1:2 for FullRes / Hybrid / faster ratios). */
    if (g_tlm_boost_state != TLM_BOOST_IDLE && !is_armed()) {
        uint8_t is_full = (g_rate->payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
        uint8_t boost = ELRS_TLM_1_2;
        if (!is_full && g_cfg.switch_mode == ELRS_SW_WIDE_OR_8CH) {
            if (cfg_tlm <= ELRS_TLM_1_8 || cfg_tlm == ELRS_TLM_RACE) {
                boost = ELRS_TLM_1_8;
            }
        }
        eff = boost;
        g_tlm_boost_state = TLM_BOOST_ACTIVE;
    }
    /* A6 fix: in Race mode arming transition, send eff=OFF in SYNC but keep active
     * g_tlm_denom until confirming SYNCs finish so skip_sync does not fire prematurely. */
    if (cfg_tlm == ELRS_TLM_RACE && is_armed() && g_connected && g_race_sync_left > 0u) {
        return eff;
    }
    g_tlm_denom = elrs_tlm_ratio_to_denom(eff);
    return eff;
}

static void msp_queue_clear(void) {
    g_msp_q_head = 0u;
    g_msp_q_tail = 0u;
    g_msp_start_ms = 0u;
}

static int msp_queue_push(const uint8_t *data, uint8_t len) {
    if (len == 0u || len > ELRS_MSP_BUF_MAX) return 0;
    uint8_t next = (uint8_t)((g_msp_q_head + 1u) % MSP_Q_SLOTS);
    if (next == g_msp_q_tail) return 0; /* Full */
    memcpy(g_msp_q_data[g_msp_q_head], data, len);
    g_msp_q_len[g_msp_q_head] = len;
    g_msp_q_head = next;
    return 1;
}

static void set_active_power(uint8_t idx) {
    if (idx >= MAMBO_PWR_COUNT) idx = MAMBO_PWR_DEFAULT_IDX;
    if (idx > g_cfg.power_idx)  idx = g_cfg.power_idx;
    g_dyn_pwr_idx = idx;
    sx1281_set_power_idx(idx);
    g_link_stats.uplink_tx_power = sx1281_pwr_idx_to_crsf(idx);
}

static void dynpower_reset(void) {
    g_dyn_lq_mavg     = 100u << 16;
    g_dyn_rssi_sum    = 0;
    g_dyn_rssi_cnt    = 0u;
    g_dyn_evt         = DYN_EVT_NONE;
    g_dyn_last_tlm_ms = millis();
    uint8_t bench_pwr = (g_cfg.power_idx < 1u) ? g_cfg.power_idx : 1u;
    set_active_power((g_cfg.dyn_power && !is_armed()) ? bench_pwr : g_cfg.power_idx);
}

static void dynpower_update(uint32_t now) {
    uint8_t evt = g_dyn_evt;
    g_dyn_evt = DYN_EVT_NONE;
    int8_t rssi = g_ul_rssi_dbm;
    int8_t snr_scaled = g_ul_snr_scaled;

    if (!g_cfg.dyn_power) {
        /* Fixed Power mode: hold exact configured TX Power (do NOT silently drop at close range) */
        if (g_dyn_pwr_idx != g_cfg.power_idx) {
            set_active_power(g_cfg.power_idx);
        }
        return;
    }

    /* Close-range RX LNA overload guard (active in Dynamic Power mode) */
    if (evt == DYN_EVT_TLM && rssi >= -5 && g_dyn_pwr_idx > 0u) {
        set_active_power((uint8_t)(g_dyn_pwr_idx - 1u));
        return;
    }

    uint8_t armed     = is_armed();
    uint8_t bench_pwr = (g_cfg.power_idx < 1u) ? g_cfg.power_idx : 1u; /* 25mW (-18 dBm) bench floor */

    /* Disarmed: hold at coolest floor to protect fanless Mambo PA at 500mW/1W */
    if (!armed) {
        if (g_dyn_pwr_idx != bench_pwr) set_active_power(bench_pwr);
        g_dyn_rssi_sum = 0;
        g_dyn_rssi_cnt = 0u;
        return;
    }

    /* Armed without telemetry or disconnected: immediately ramp to configured Max Power */
    if (!g_connected || g_tlm_denom == 1u) {
        if (g_dyn_pwr_idx != g_cfg.power_idx) set_active_power(g_cfg.power_idx);
        return;
    }

    /* A7 fix: only bump power on EXPLICIT missed telemetry slots (dynpower.cpp:102-118) */
    if (evt == DYN_EVT_MISSED) {
        uint32_t ls_int = ((uint32_t)g_tlm_denom * (uint32_t)g_rate->interval_us) / 500u;
        if (ls_int < 512u) ls_int = 512u;
        if ((uint32_t)(now - g_dyn_last_tlm_ms) > (ls_int + 2u) && g_dyn_pwr_idx < g_cfg.power_idx) {
            set_active_power((uint8_t)(g_dyn_pwr_idx + 1u));
        }
        return;
    }

    if (evt != DYN_EVT_TLM) return;

    g_dyn_last_tlm_ms = now;
    uint32_t lq     = g_link_stats.uplink_lq;
    uint32_t lq_avg = g_dyn_lq_mavg >> 16;
    g_dyn_lq_mavg   = (7u * g_dyn_lq_mavg + (lq << 16)) >> 3;

    /* Emergency boost on sudden LQ drop >= 20% or LQ <= 50% (dynpower.cpp:138) */
    if (((int32_t)lq_avg - (int32_t)lq) >= 20 || lq <= 50u) {
        set_active_power(g_cfg.power_idx);
        return;
    }

    uint8_t start_pwr = g_dyn_pwr_idx;
    int8_t snr_up = s_rate_snr_up[g_rate->index];
    int8_t snr_dn = s_rate_snr_dn[g_rate->index];

    if (snr_up == DYNPWR_SNR_NONE) {
        /* FLRC rates (D250..F1000): RSSI-based Dynamic Power (dynpower.cpp:145-169) */
        g_dyn_rssi_sum += (int32_t)rssi;
        g_dyn_rssi_cnt++;
        if (g_dyn_rssi_cnt >= 5u) {
            int32_t avg_rssi = g_dyn_rssi_sum / 5;
            g_dyn_rssi_sum = 0;
            g_dyn_rssi_cnt = 0u;
            int32_t sens = (int32_t)s_rate_sens_dbm[g_rate->index];
            if (avg_rssi < (sens + 15) && g_dyn_pwr_idx < g_cfg.power_idx) {
                set_active_power((uint8_t)(g_dyn_pwr_idx + 1u));
            } else if (avg_rssi > (sens + 21) && lq_avg >= 95u && g_dyn_pwr_idx > bench_pwr) {
                set_active_power((uint8_t)(g_dyn_pwr_idx - 1u));
            }
        }
    } else {
        /* LoRa rates (50Hz..500Hz): SNR-based Dynamic Power (dynpower.cpp:172-189) */
        if (snr_scaled >= snr_dn && lq_avg >= 95u && g_dyn_pwr_idx > bench_pwr) {
            set_active_power((uint8_t)(g_dyn_pwr_idx - 1u));
        }
        int32_t snr_cur = (int32_t)snr_scaled;
        uint8_t headroom = (uint8_t)(g_cfg.power_idx - g_dyn_pwr_idx);
        while (snr_cur <= (int32_t)snr_up && headroom > 0u) {
            set_active_power((uint8_t)(g_dyn_pwr_idx + 1u));
            snr_cur += 8; /* SNR_SCALE(2) = 2.0 dB per power doubling */
            headroom--;
        }
    }

    if (g_dyn_pwr_idx == start_pwr && lq <= 85u && g_dyn_pwr_idx < g_cfg.power_idx) {
        set_active_power((uint8_t)(g_dyn_pwr_idx + 1u));
    }
}

/* ---- RF Configuration & Rate Switch ---- */
static void apply_rf_rate(uint8_t rate_idx, uint8_t binding_mode) {
    rf_irqs_disable();
    g_busy_tx = 0u;
    g_tlm_phase = TLM_PHASE_TX;

    if (rate_idx >= ELRS_RATE_COUNT) rate_idx = ELRS_RATE_IDX_250;
    g_rate = &g_elrs_rates[rate_idx];
    g_in_binding = binding_mode ? 1u : 0u;

    uint8_t is_full = (g_rate->payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
    elrs_crc2_init(&g_crc, is_full ? 16u : 14u, is_full ? ELRS_CRC16_POLY : ELRS_CRC14_POLY);
    g_crc_init = binding_mode ? 0u : elrs_crc_init_from_uid(g_cfg.uid);

    if (!binding_mode) {
        elrs_fhss_build(&g_fhss, elrs_uid_mac_seed(g_cfg.uid));
    }
    g_fhss.ptr   = 0u;
    g_ota_nonce  = 0u;
    g_sync_slot  = 0u;
    g_hyb_sw_idx = 0u;
    g_full_hi_aux = 0u;
    g_connected  = 0u;
    g_last_tlm_ms = 0u;
    /* Pre-populate DVDA channel snapshot so first packet group after rate switch/boot is valid */
    for (unsigned i = 0u; i < 16u; i++) {
        g_dvda_ch_snap[i] = g_ch_crsf[i];
    }
    elrs_lq_reset(&g_lq);

    elrs_sr_init(&g_tlm_recv, g_tlm_crsf_buf, sizeof(g_tlm_crsf_buf),
                 is_full ? ELRS8_TLM_MAX_PKGS : ELRS4_TLM_MAX_PKGS);
    if (!binding_mode) {
        elrs_ss_reset(&g_msp_sender, ELRS_MSP_MAX_PKGS);
        msp_queue_clear();
    }
    g_tlm_boost_state = TLM_BOOST_IDLE;
    g_race_sync_left  = 0u;
    g_otx_offset_10   = 0;
    g_otx_win         = 0u;

    mambo_set_tx_antenna(g_cfg.tx_antenna);
    (void)compute_effective_tlm_ratio();
    g_link_stats.rf_mode = g_rate->enum_rate;

    uint8_t invert_iq = (binding_mode || (g_cfg.uid[5] & 1u)) ? 1u : 0u;
    if (binding_mode) {
        /* Bind always uses cool bench power (25 mW) */
        set_active_power((g_cfg.power_idx < 1u) ? g_cfg.power_idx : 1u);
    } else {
        dynpower_reset();
    }
    sx1281_config_rate(g_rate, elrs_fhss_initial_freq(), invert_iq,
                       elrs_uid_mac_seed(g_cfg.uid), g_crc_init);

    g_sync_spam = binding_mode ? 0u : 4u;
    g_sync_spam_after = binding_mode ? 0u : 4u;
    g_last_sync_ms = millis();

    if (!g_wifi_mode && g_sx.init_ok) {
        rf_irqs_enable(g_rate->interval_us);
    }
}

static void enter_binding_mode(void) {
    if (g_wifi_mode || !g_sx.init_ok) return;
    msp_queue_clear();
    g_msp_active_buf[0] = MSP_ELRS_BIND;
    g_msp_active_buf[1] = g_cfg.uid[2];
    g_msp_active_buf[2] = g_cfg.uid[3];
    g_msp_active_buf[3] = g_cfg.uid[4];
    g_msp_active_buf[4] = g_cfg.uid[5];
    g_bind_sent = 0u;
    elrs_ss_reset(&g_msp_sender, ELRS_MSP_MAX_PKGS);
    elrs_ss_set_data(&g_msp_sender, g_msp_active_buf, 5u);
    g_next_msp = 1u;
    apply_rf_rate(ELRS_RATE_IDX_BIND, 1u);
}

static void exit_binding_mode(void) {
    elrs_ss_reset(&g_msp_sender, ELRS_MSP_MAX_PKGS);
    msp_queue_clear();
    apply_rf_rate(g_cfg.rate_idx, 0u);
}

/* ---- Core ExpressLRS 3.5.6 TX/RX ISRs (same NVIC prio -> zero race!) ---- */
static void send_rc_packet_isr(void) {
    uint8_t num_sends = g_rate->num_sends;
    uint8_t is_group_head = (num_sends <= 1u || (g_ota_nonce % num_sends) == 0u) ? 1u : 0u;
    if (is_group_head) {
        sample_freedomtx_channels();
        for (unsigned i = 0u; i < 16u; i++) g_dvda_ch_snap[i] = g_ch_crsf[i];
    }
    g_busy_tx = 1u;

    ElrsOtaPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    uint8_t is_full = (g_rate->payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
    uint32_t now_ms = millis();
    uint32_t sync_int = (g_connected && g_cfg.tlm_ratio != ELRS_TLM_RACE)
                      ? g_rate->sync_int_conn_ms
                      : g_rate->sync_int_disconn_ms;
    uint8_t skip_sync = (g_in_binding || (g_cfg.tlm_ratio == ELRS_TLM_RACE && is_armed() && g_tlm_denom == 1u && g_race_sync_left == 0u)) ? 1u : 0u;
    uint8_t nonce_hop = (uint8_t)(g_ota_nonce % g_rate->fhss_hop_int);

    if ((g_sync_spam || (g_sync_spam_after && elrs_fhss_on_sync(&g_fhss))) &&
        (nonce_hop == 1u || nonce_hop == 2u)) {
        uint8_t eff_tlm = compute_effective_tlm_ratio();
        uint8_t sync_rate = g_sync_spam ? g_cfg.rate_idx : g_rate->index;
        if (g_sync_spam) g_sync_spam--;
        if (g_race_sync_left > 0u) {
            g_race_sync_left--;
            if (g_race_sync_left == 0u && g_cfg.tlm_ratio == ELRS_TLM_RACE && is_armed()) {
                g_tlm_denom = 1u; /* Both confirming SYNCs sent -> switch TX to OFF cleanly */
            }
        }
        if (g_sync_spam_after && sync_rate == g_rate->index) {
            g_sync_spam_after--;
            if (g_connected) g_sync_spam_after = 0u;
        }
        g_last_sync_ms = now_ms;
        elrs_pack_sync(&pkt, is_full, g_fhss.ptr, g_ota_nonce, sync_rate,
                       eff_tlm, g_cfg.switch_mode, g_cfg.uid,
                       g_cfg.model_match, g_model_id, g_in_binding);
        g_sync_slot = 0u;
    } else if (!skip_sync && ((g_sync_slot / 2u) <= nonce_hop) &&
               ((uint32_t)(now_ms - g_last_sync_ms) > sync_int) &&
               elrs_fhss_on_sync(&g_fhss)) {
        uint8_t eff_tlm = compute_effective_tlm_ratio();
        g_last_sync_ms = now_ms;
        elrs_pack_sync(&pkt, is_full, g_fhss.ptr, g_ota_nonce, g_rate->index,
                       eff_tlm, g_cfg.switch_mode, g_cfg.uid,
                       g_cfg.model_match, g_model_id, g_in_binding);
        g_sync_slot = (uint8_t)((g_sync_slot + 1u) % (g_rate->fhss_hop_int * 2u));
    } else if (g_next_msp && elrs_ss_is_active(&g_msp_sender)) {
        if (is_full) {
            pkt.full.msp_ul.packetType   = PACKET_TYPE_MSPDATA;
            pkt.full.msp_ul.packageIndex = elrs_ss_get_payload(&g_msp_sender, pkt.full.msp_ul.payload, ELRS8_MSP_BYTES);
            pkt.full.msp_ul.tlmFlag      = 0u;
        } else {
            pkt.std.type                = PACKET_TYPE_MSPDATA;
            pkt.std.crcHigh             = 0u;
            pkt.std.msp_ul.packageIndex = elrs_ss_get_payload(&g_msp_sender, pkt.std.msp_ul.payload, ELRS4_MSP_BYTES);
            pkt.std.msp_ul.tlmFlag      = 0u;
        }
        g_next_msp = 0u;
        if (g_in_binding) g_bind_sent++;
    } else {
        g_next_msp = 1u;
        uint8_t confirm = g_tlm_recv.confirm;
        if (is_full) {
            uint8_t hi = g_full_hi_aux;
            elrs_pack_rc_ota8(&pkt, g_dvda_ch_snap, g_cfg.switch_mode, &hi, confirm, g_link_stats.uplink_tx_power);
            g_full_hi_aux = hi;
        } else if (g_cfg.switch_mode == ELRS_SW_WIDE_OR_8CH) {
            elrs_pack_rc_ota4_wide(&pkt, g_dvda_ch_snap, g_ota_nonce, confirm, g_tlm_denom, g_link_stats.uplink_tx_power);
        } else {
            uint8_t sw = g_hyb_sw_idx;
            elrs_pack_rc_ota4_hybrid(&pkt, g_dvda_ch_snap, &sw, confirm);
            g_hyb_sw_idx = sw;
        }
    }

    if (is_full) {
        elrs_gen_crc_ota8(&pkt, &g_crc, g_crc_init);
    } else {
        elrs_gen_crc_ota4(&pkt, &g_crc, g_crc_init, g_cfg.switch_mode, g_ota_nonce, g_rate->fhss_hop_int);
    }

    sx1281_tx_nb(pkt.raw, g_rate->payload_len);
    g_tx_pkts++;

    /* Feed the 0x3A handset-sync estimator only on the first packet of each DVDA group
     * (exact official tx_main.cpp:680-683 cadence). */
    if (!g_in_binding && is_group_head) {
        handset_sync_on_tx();
    }
}

static void tim13_isr_handler(void) {
    if (g_wifi_mode) return;

    if (!g_in_binding) {
        g_ota_nonce++;
    }

    if (g_tlm_phase == TLM_PHASE_PRE_RX_GAP) {
        g_tlm_phase = TLM_PHASE_EXPECT_TLM;
        g_link_stats.downlink_lq = elrs_lq_get(&g_lq);
        elrs_lq_inc(&g_lq);
        return;
    }

    /* A7 fix: explicitly signal missed telemetry slot to Dynamic Power (tx_main.cpp:715) */
    if (g_tlm_phase == TLM_PHASE_EXPECT_TLM && !g_lq.cur_set) {
        g_dyn_evt = DYN_EVT_MISSED;
    }

    g_tlm_phase = TLM_PHASE_TX;
    send_rc_packet_isr();
}

static void process_link_stats(const ElrsOtaLinkStats *ls) {
    g_link_stats.uplink_rssi_1  = (uint8_t)(-(int8_t)(ls->uplink_RSSI_1));
    g_link_stats.uplink_rssi_2  = (uint8_t)(-(int8_t)(ls->uplink_RSSI_2));
    g_link_stats.uplink_lq      = ls->lq;
    g_link_stats.uplink_snr     = (int8_t)(ls->SNR / 4);
    g_link_stats.active_antenna = ls->antenna;
    g_model_match_ok            = ls->modelMatch;
    g_ul_rssi_dbm               = (int8_t)(-(int8_t)(ls->antenna == 0u ? ls->uplink_RSSI_1 : ls->uplink_RSSI_2));
    g_ul_snr_scaled             = ls->SNR;
    g_dyn_evt                   = DYN_EVT_TLM;
    elrs_ss_confirm(&g_msp_sender, ls->mspConfirm);
}

static void exti15_10_isr_handler(void) {
    if (!(EXTI->PR & (1u << 11u))) return;
    EXTI->PR = (1u << 11u); /* Clear EXTI11 pending */
    if (g_wifi_mode) return;

    uint16_t irq = sx1281_get_irq();
    if (irq & SX_IRQ_TX_DONE) {
        mambo_fem_standby();
        sx1281_set_tx_done(); /* A1 fix: clear SX_OP_TX -> SX_OP_FS on TX_DONE! */
        sx1281_commit_power();
        if (g_busy_tx) {
            /* HandleFHSS (tx_main.cpp:436) */
            if (!g_in_binding && (((g_ota_nonce + 1u) % g_rate->fhss_hop_int) == 0u)) {
                sx1281_set_freq_reg(elrs_fhss_next_freq(&g_fhss));
            }
            /* HandlePrepareForTLM (tx_main.cpp:466) */
            if (!g_in_binding && g_tlm_denom != 1u && (((g_ota_nonce + 1u) % g_tlm_denom) == 0u)) {
                sx1281_rx_nb();
                g_tlm_phase = TLM_PHASE_PRE_RX_GAP;
            }
            g_busy_tx = 0u;
        }
    } else if (irq & SX_IRQ_RX_DONE) {
        mambo_fem_standby();
        if (!g_busy_tx && !g_lq.cur_set) {
            ElrsOtaPacket rx;
            memset(&rx, 0, sizeof(rx));
            if (sx1281_read_rx_packet(irq, rx.raw, g_rate->payload_len)) {
                uint8_t is_full = (g_rate->payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
                int crc_ok = is_full
                           ? elrs_val_crc_ota8(&rx, &g_crc, g_crc_init)
                           : elrs_val_crc_ota4(&rx, &g_crc, g_crc_init);
                if (crc_ok && rx.std.type == PACKET_TYPE_TLM) {
                    g_last_tlm_ms = millis();
                    g_rx_pkts++;
                    elrs_lq_add(&g_lq);
                    sx1281_update_packet_stats();
                    g_link_stats.downlink_rssi_1 = (uint8_t)g_sx.last_rssi;
                    g_link_stats.downlink_snr    = (int8_t)(g_sx.last_snr_raw / 4);

                    if (is_full) {
                        if (rx.full.tlm_dl.containsLinkStats) {
                            process_link_stats(&rx.full.tlm_dl.ul_link_stats.stats);
                            elrs_sr_receive(&g_tlm_recv, rx.full.tlm_dl.packageIndex & ELRS8_TLM_MAX_PKGS,
                                            rx.full.tlm_dl.ul_link_stats.payload, 6u);
                        } else {
                            elrs_sr_receive(&g_tlm_recv, rx.full.tlm_dl.packageIndex & ELRS8_TLM_MAX_PKGS,
                                            rx.full.tlm_dl.payload, 10u);
                        }
                    } else {
                        if (rx.std.tlm_dl.type == ELRS_TLM_TYPE_LINK) {
                            process_link_stats(&rx.std.tlm_dl.ul_link_stats.stats);
                        } else if (rx.std.tlm_dl.type == ELRS_TLM_TYPE_DATA) {
                            elrs_sr_receive(&g_tlm_recv, rx.std.tlm_dl.packageIndex & ELRS4_TLM_MAX_PKGS,
                                            rx.std.tlm_dl.payload, 5u);
                        }
                    }
                }
            }
        }
    }
    if (irq != 0u) sx1281_clear_irq(SX_IRQ_ALL);
}

/* ---- CRSF CRC8, FIFO & String Formatters ---- */
static uint8_t crsf_crc8_poly(const uint8_t *buf, uint32_t len, uint8_t poly) {
    uint8_t crc = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ poly) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static uint8_t crsf_crc8(const uint8_t *buf, uint32_t len) {
    return crsf_crc8_poly(buf, len, 0xD5u);
}

static uint32_t fifo_free(const CrsfFifo256 *f) {
    return (uint8_t)(f->tail - 1u - f->head);
}

static int fifo_pop(CrsfFifo256 *f, uint8_t *out) {
    uint32_t h = f->head & 0xFFu;
    uint32_t t = f->tail & 0xFFu;
    if (h == t) return 0;
    *out = f->data[t];
    f->tail = (t + 1u) & 0xFFu;
    return 1;
}

static void fifo_push_frame(CrsfFifo256 *f, const uint8_t *frame, uint32_t len) {
    if (len > 64u || fifo_free(f) < len) return;
    uint32_t h = f->head & 0xFFu;
    for (uint32_t i = 0u; i < len; i++) {
        f->data[h] = frame[i];
        h = (h + 1u) & 0xFFu;
    }
    f->head = h;
}

static void send_crsf(const uint8_t *payload, uint32_t pay_len) {
    uint8_t pkt[64];
    if (pay_len + 3u > sizeof(pkt)) return;
    pkt[0] = 0xC8u;
    pkt[1] = (uint8_t)(pay_len + 1u);
    memcpy(&pkt[2], payload, pay_len);
    pkt[2u + pay_len] = crsf_crc8(payload, pay_len);
    fifo_push_frame(&SHARED->tx_to_host, pkt, pay_len + 3u);
}

static char hex_nib(uint8_t n) { n &= 0xFu; return (n < 10u) ? (char)('0' + n) : (char)('A' + n - 10u); }
static uint32_t app_str(uint8_t *d, uint32_t p, const char *s) { while (*s) d[p++] = (uint8_t)(*s++); return p; }
static uint32_t app_hex8(uint8_t *d, uint32_t p, uint8_t v) { d[p++] = (uint8_t)hex_nib(v >> 4); d[p++] = (uint8_t)hex_nib(v); return p; }
static uint32_t app_u32(uint8_t *d, uint32_t p, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0u) { d[p++] = '0'; return p; }
    while (v > 0u && n < 10) { t[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (n > 0) d[p++] = (uint8_t)t[--n];
    return p;
}

/* ---- CRSF Device Menu (Compatible with TBS Agent Lite AND elrsV3.lua) ---- */
#define MENU_PARAM_COUNT 12u

static void send_model_id_ack(uint8_t dest) {
    /* FreedomTX 1.3.0 @ 0x0804EAC0 expects 0x32 / 0x10 / 0x07 / <modelId> + CRC8(0xBA) */
    uint8_t p[7];
    p[0] = 0x32u;
    p[1] = dest;
    p[2] = 0xEEu;
    p[3] = 0x10u;
    p[4] = 0x07u;
    p[5] = g_model_id;
    p[6] = crsf_crc8_poly(p, 6u, 0xBAu);
    send_crsf(p, 7u);
}

static void send_handset_sync(void) {
    /* FreedomTX 1.3.0 @ 0x080129C0 native CRSF 0x3A Handset Sync (subcmd 0x10).
     * Byte layout verified: [0xC8][len][0x3A][0xEA][0xEE][0x10][rate BE:4][offset BE:4][crc8]
     * offset is in 0.1 us units with 100 us (1000) of safety headroom, exactly as
     * CRSFHandset::sendSyncPacketToTX() (update happens at TX time in send_rc_packet_isr). */
    int32_t offset_10 = g_otx_offset_10 - 1000;
    uint32_t period_us = (uint32_t)g_rate->interval_us * (uint32_t)g_rate->num_sends;
    uint32_t rate_10   = period_us * 10u;

    uint8_t p[12];
    p[0]  = 0x3Au;
    p[1]  = 0xEAu; /* CRSF_ADDRESS_RADIO_TRANSMITTER (both bytes verified by FreedomTX parser) */
    p[2]  = 0xEEu;
    p[3]  = 0x10u; /* CRSF_HANDSET_SUBCMD_TIMING */
    p[4]  = (uint8_t)(rate_10 >> 24);
    p[5]  = (uint8_t)(rate_10 >> 16);
    p[6]  = (uint8_t)(rate_10 >> 8);
    p[7]  = (uint8_t)(rate_10);
    uint32_t uoff = (uint32_t)offset_10;
    p[8]  = (uint8_t)(uoff >> 24);
    p[9]  = (uint8_t)(uoff >> 16);
    p[10] = (uint8_t)(uoff >> 8);
    p[11] = (uint8_t)(uoff);
    send_crsf(p, 12u);
}

/* Called at the exact instant a packet is handed to the SX1281 (mirrors CRSFHandset::JustSentRFpacket) */
static void handset_sync_on_tx(void) {
    if (g_last_crsf_rc_us == 0u) return;
    int32_t interval = (int32_t)((uint32_t)g_rate->interval_us * (uint32_t)g_rate->num_sends);
    if (interval <= 0) return;
    /* delta = elapsed since the handset produced the RC packet (official sign convention!) */
    int32_t delta = (int32_t)(mambo_micros() - g_last_crsf_rc_us);
    if (delta < 0) delta = 0;

    if (delta >= interval) {
        /* Missed/late handset packet -> force resync (CRSFHandset.cpp JustSentRFpacket) */
        g_otx_offset_10 = -(delta % interval) * 10;
        g_otx_win = 0u;
        g_last_otx_sync_ms = 0u; /* force an immediate sync packet */
    } else {
        uint32_t win_size = (uint32_t)(20000 / interval);
        if (win_size < 1u) win_size = 1u;
        if (g_otx_win < win_size) g_otx_win++;
        g_otx_offset_10 = ((int32_t)g_otx_offset_10 * (int32_t)(g_otx_win - 1u) + delta * 10) / (int32_t)g_otx_win;
    }
}

static void queue_model_match_msp(uint8_t mm_enabled) {
    /* Official ExpressLRS 3.5.6 CRSF::AddMspMessage (CRSF.cpp:150-175) -> rx_main.cpp */
    uint8_t m[12];
    m[0]  = 0x00u; /* CRSF_ADDRESS_BROADCAST */
    m[1]  = 10u;
    m[2]  = 0x7Cu; /* CRSF_FRAMETYPE_MSP_WRITE */
    m[3]  = 0xECu; /* CRSF_ADDRESS_CRSF_RECEIVER */
    m[4]  = 0xEAu; /* CRSF_ADDRESS_RADIO_TRANSMITTER */
    m[5]  = 0x30u; /* MSP v1 header */
    m[6]  = 2u;    /* payloadSize */
    m[7]  = MSP_SET_RX_CONFIG;
    m[8]  = MSP_ELRS_MODEL_ID;
    m[9]  = mm_enabled ? g_model_id : 0xFFu;
    m[10] = (uint8_t)(m[6] ^ m[7] ^ m[8] ^ m[9]); /* MSP v1 XOR checksum */
    m[11] = crsf_crc8(&m[2], 9u);
    if (msp_queue_push(m, 12u)) {
        if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
        g_tlm_boost_end_ms = millis() + 2500u;
        g_sync_spam = 4u;
    }
}

static void send_device_info(uint8_t dest) {
    uint8_t p[56];
    uint32_t n = 0u;
    p[n++] = 0x29u; /* DEVICE_INFO */
    p[n++] = dest;
    p[n++] = 0xEEu;
    n = app_str(p, n, "Mambo ELRS 2.4G"); p[n++] = 0u;
    p[n++] = 'E'; p[n++] = 'L'; p[n++] = 'R'; p[n++] = 'S';
    p[n++] = 0x00u; p[n++] = 0x00u; p[n++] = 0x00u; p[n++] = 0x01u;
    p[n++] = 0x00u; p[n++] = 0x03u; p[n++] = 0x05u; p[n++] = 0x06u; /* v3.5.6 */
    p[n++] = MENU_PARAM_COUNT;
    p[n++] = 0u;
    send_crsf(p, n);
}

static void send_elrs_status(uint8_t dest) {
    uint8_t p[44];
    uint32_t n = 0u;
    p[n++] = 0x2Eu; /* ELRS_STATUS */
    p[n++] = dest;
    p[n++] = 0xEEu;
    p[n++] = 0u; /* bad pkts */
    uint32_t eff_us = (uint32_t)g_rate->interval_us * (uint32_t)g_rate->num_sends;
    uint16_t good = (uint16_t)(1000000u / (eff_us ? eff_us : 4000u));
    p[n++] = (uint8_t)(good >> 8);
    p[n++] = (uint8_t)(good & 0xFFu);
    uint8_t mm_err = (g_connected && !g_model_match_ok) ? 1u : 0u;
    uint8_t armed  = is_armed();
    uint8_t flags  = (g_connected ? 1u : 0u)
                   | (mm_err ? 4u : 0u)
                   | (armed ? 8u : 0u)
                   | ((g_wifi_mode || g_in_binding) ? 16u : 0u);
    p[n++] = flags;
    if (mm_err)            n = app_str(p, n, "Model Mismatch");
    else if (armed)        n = app_str(p, n, "Armed");
    else if (g_wifi_mode)  n = app_str(p, n, "WiFi OTA Active");
    else if (g_in_binding) n = app_str(p, n, "Binding...");
    p[n++] = 0u;
    send_crsf(p, n);
}

/* Multi-chunk CRSF 0x2B sender (max 54 data bytes per chunk) */
static void send_param_chunked(uint8_t dest, uint8_t field_id, uint8_t req_chunk,
                               const uint8_t *body, uint32_t body_len) {
    const uint32_t chunk_max = 52u;
    uint32_t chunk_cnt = (body_len + chunk_max - 1u) / chunk_max;
    if (chunk_cnt == 0u) chunk_cnt = 1u;
    if (req_chunk >= chunk_cnt) return;

    uint32_t off = (uint32_t)req_chunk * chunk_max;
    uint32_t rem = body_len - off;
    uint32_t sz  = (rem > chunk_max) ? chunk_max : rem;

    uint8_t p[60];
    p[0] = 0x2Bu; /* PARAMETER_SETTINGS_ENTRY */
    p[1] = dest;
    p[2] = 0xEEu;
    p[3] = field_id;
    p[4] = (uint8_t)(chunk_cnt - req_chunk - 1u);
    memcpy(&p[5], &body[off], sz);
    send_crsf(p, 5u + sz);
}

static void send_param_entry(uint8_t dest, uint8_t field_id, uint8_t chunk) {
    uint8_t b[160];
    uint32_t n = 0u;

    if (field_id == 0u) {
        /* Root Folder (required by TBS Agent Lite & elrsV3.lua) */
        b[n++] = 0u;    /* parent */
        b[n++] = 0x0Bu; /* CRSF_FOLDER */
        n = app_str(b, n, "Mambo ELRS"); b[n++] = 0u;
        for (uint8_t i = 1u; i <= MENU_PARAM_COUNT; i++) b[n++] = i;
        b[n++] = 0xFFu;
    } else if (field_id == 1u) {
        b[n++] = 0u; b[n++] = 0x09u; /* TEXT_SELECTION */
        n = app_str(b, n, "Packet Rate"); b[n++] = 0u;
        n = app_str(b, n, "50Hz;100Hz Full;150Hz;250Hz;333Hz Full;500Hz;D250;D500;F500;F1000"); b[n++] = 0u;
        b[n++] = rate_to_menu(g_cfg.rate_idx); b[n++] = 0u; b[n++] = 9u; b[n++] = 3u;
        b[n++] = 0u; /* units */
    } else if (field_id == 2u) {
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "Telem Ratio"); b[n++] = 0u;
        n = app_str(b, n, "Std;Off;1:128;1:64;1:32;1:16;1:8;1:4;1:2;Race"); b[n++] = 0u;
        b[n++] = g_cfg.tlm_ratio; b[n++] = 0u; b[n++] = 9u; b[n++] = 0u;
        b[n++] = 0u;
    } else if (field_id == 3u) {
        uint8_t is_full = (g_elrs_rates[g_cfg.rate_idx].payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "Switch Mode"); b[n++] = 0u;
        if (is_full) n = app_str(b, n, "8ch;16ch/2;12ch");
        else         n = app_str(b, n, "Wide;Hybrid");
        b[n++] = 0u;
        uint8_t max_sw = is_full ? 2u : 1u;
        uint8_t val = (g_cfg.switch_mode > max_sw) ? 0u : g_cfg.switch_mode;
        b[n++] = val; b[n++] = 0u; b[n++] = max_sw; b[n++] = 0u;
        b[n++] = 0u;
    } else if (field_id == 4u) {
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "TX Power"); b[n++] = 0u;
        n = app_str(b, n, "10;25;50;100;250;500;1000"); b[n++] = 0u;
        b[n++] = g_cfg.power_idx; b[n++] = 0u; b[n++] = (uint8_t)(MAMBO_PWR_COUNT - 1u); b[n++] = MAMBO_PWR_DEFAULT_IDX;
        n = app_str(b, n, "mW"); b[n++] = 0u;
    } else if (field_id == 5u) {
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "Dynamic Power"); b[n++] = 0u;
        n = app_str(b, n, "Off;Dyn"); b[n++] = 0u;
        b[n++] = g_cfg.dyn_power; b[n++] = 0u; b[n++] = 1u; b[n++] = 0u;
        b[n++] = 0u;
    } else if (field_id == 6u) {
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "TX Antenna"); b[n++] = 0u;
        n = app_str(b, n, "Internal;External"); b[n++] = 0u;
        b[n++] = g_cfg.tx_antenna; b[n++] = 0u; b[n++] = 1u; b[n++] = 0u;
        b[n++] = 0u;
    } else if (field_id == 7u) {
        b[n++] = 0u; b[n++] = 0x09u;
        n = app_str(b, n, "Model Match"); b[n++] = 0u;
        n = app_str(b, n, "Off;On"); b[n++] = 0u;
        b[n++] = g_cfg.model_match; b[n++] = 0u; b[n++] = 1u; b[n++] = 0u;
        n = app_str(b, n, " (ID:");
        n = app_u32(b, n, g_model_id);
        n = app_str(b, n, ")");
        b[n++] = 0u;
    } else if (field_id == 8u) {
        b[n++] = 0u; b[n++] = 0x0Du; /* COMMAND */
        n = app_str(b, n, "Bind"); b[n++] = 0u;
        b[n++] = g_in_binding ? 2u : 0u;
        b[n++] = 100u;
        n = app_str(b, n, g_in_binding ? "Binding..." : "Click to Bind"); b[n++] = 0u;
    } else if (field_id == 9u) {
        b[n++] = 0u; b[n++] = 0x0Du;
        n = app_str(b, n, "WiFi Update"); b[n++] = 0u;
        b[n++] = g_wifi_mode ? 2u : 0u;
        b[n++] = 200u;
        if (g_wifi_mode)   n = app_str(b, n, "Mambo WiFi /ws");
        else if (is_armed()) n = app_str(b, n, "Disarm first");
        else               n = app_str(b, n, "Enable WiFi OTA");
        b[n++] = 0u;
    } else if (field_id == 10u) {
        uint8_t sending = (g_rx_wifi_msg_ms != 0u && (uint32_t)(millis() - g_rx_wifi_msg_ms) < 2000u) ? 1u : 0u;
        b[n++] = 0u; b[n++] = 0x0Du;
        n = app_str(b, n, "RX WiFi"); b[n++] = 0u;
        b[n++] = sending ? 2u : 0u;
        b[n++] = 50u;
        if (sending)          n = app_str(b, n, "Sent to RX");
        else if (!g_connected) n = app_str(b, n, "Connect RX first");
        else if (is_armed())  n = app_str(b, n, "Disarm first");
        else                  n = app_str(b, n, "Put RX in WiFi");
        b[n++] = 0u;
    } else if (field_id == 11u) {
        b[n++] = 0u; b[n++] = 0x0Du;
        n = app_str(b, n, "Reboot->TBS"); b[n++] = 0u;
        b[n++] = 0u; b[n++] = 20u;
        n = app_str(b, n, is_armed() ? "Disarm first" : "Switch to Tracer"); b[n++] = 0u;
    } else if (field_id == 12u) {
        b[n++] = 0u; b[n++] = 0x0Cu; /* INFO */
        n = app_str(b, n, "UID/Link"); b[n++] = 0u;
        n = app_hex8(b, n, g_cfg.uid[2]);
        n = app_hex8(b, n, g_cfg.uid[3]);
        n = app_hex8(b, n, g_cfg.uid[4]);
        n = app_hex8(b, n, g_cfg.uid[5]);
        n = app_str(b, n, g_connected ? " C " : " - ");
        n = app_u32(b, n, g_link_stats.uplink_lq);
        n = app_str(b, n, " ");
        uint8_t pidx = sx1281_get_power_idx();
        if (pidx >= MAMBO_PWR_COUNT) pidx = MAMBO_PWR_DEFAULT_IDX;
        n = app_str(b, n, s_pwr_short[pidx]);
        b[n++] = 0u;
    } else {
        return;
    }
    send_param_chunked(dest, field_id, chunk, b, n);
}

/* ---- Incoming Host CRSF Parser ---- */
static uint8_t  g_rx_buf[64];
static uint32_t g_rx_pos  = 0u;
static uint32_t g_rx_need = 0u;

static void handle_crsf_frame(const uint8_t *f, uint32_t total_len) {
    if (total_len < 4u) return;
    if (crsf_crc8(&f[2], total_len - 3u) != f[total_len - 1u]) return;
    uint8_t type = f[2];

    if (type == 0x16u && total_len >= 26u) {
        /* Standard 16 x 11-bit packed CRSF RC channels */
        const uint8_t *d = &f[3];
        uint32_t bitbuf = 0u;
        uint8_t  bits   = 0u;
        uint32_t bi     = 0u;
        for (unsigned ch = 0u; ch < 16u; ch++) {
            while (bits < 11u) {
                bitbuf |= ((uint32_t)d[bi++]) << bits;
                bits += 8u;
            }
            g_ch_crsf[ch] = bitbuf & 0x7FFu;
            bitbuf >>= 11;
            bits -= 11u;
        }
        g_last_crsf_rc_ms = millis();
        g_last_crsf_rc_us = mambo_micros();
    } else if (type == 0x28u && total_len >= 6u) {
        uint8_t dest = f[3], orig = f[4];
        if (dest == 0x00u || dest == 0xEEu) send_device_info(orig);
        /* Forward Device Ping to connected ELRS RX / FC (matches official CRSFHandset.cpp:383-395) */
        if ((dest == 0x00u || dest == 0xECu || dest == 0xC8u) && g_connected && !g_in_binding && !g_wifi_mode) {
            if (msp_queue_push(f, (uint8_t)total_len)) {
                if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
                g_tlm_boost_end_ms = millis() + 2500u;
            }
        }
    } else if (type == 0x2Cu && total_len >= 8u) {
        uint8_t dest = f[3], orig = f[4], field = f[5], chunk = f[6];
        if (dest == 0xEEu) {
            send_param_entry(orig, field, chunk);
        } else if ((dest == 0xECu || dest == 0xC8u) && g_connected && !g_in_binding && !g_wifi_mode) {
            if (msp_queue_push(f, (uint8_t)total_len)) {
                if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
                g_tlm_boost_end_ms = millis() + 2500u;
            }
        }
    } else if ((type == 0x7Au || type == 0x7Cu) && total_len >= 6u && total_len <= 64u) {
        /* Forward Betaflight/INAV Lua & RX MSP frames over the air */
        uint8_t dest = f[3];
        if ((dest == 0xECu || dest == 0xC8u || dest == 0x00u) && g_connected && !g_in_binding && !g_wifi_mode) {
            if (msp_queue_push(f, (uint8_t)total_len)) {
                if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
                g_tlm_boost_end_ms = millis() + 2500u;
            }
        }
    } else if (type == 0x2Du && total_len >= 8u) {
        uint8_t dest = f[3], orig = f[4], field = f[5], val = f[6];
        if (dest != 0xEEu) {
            if ((dest == 0xECu || dest == 0xC8u) && g_connected && !g_in_binding && !g_wifi_mode && total_len <= 64u) {
                if (msp_queue_push(f, (uint8_t)total_len)) {
                    if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
                    g_tlm_boost_end_ms = millis() + 2500u;
                }
            }
            return;
        }
        if (field == 0u) {
            send_elrs_status(orig);
        } else if (field == 1u && val < ELRS_RATE_COUNT) {
            g_cfg.rate_idx = s_menu_to_rate[val];
            if (g_elrs_rates[g_cfg.rate_idx].payload_len == OTA4_PACKET_SIZE && g_cfg.switch_mode > 1u) {
                g_cfg.switch_mode = 0u;
            }
            g_sync_spam = 4u;
            g_rf_reconfig_req = 1u;
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 2u && val <= ELRS_TLM_RACE) {
            g_cfg.tlm_ratio = val;
            g_sync_spam = 4u;
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 3u) {
            /* A2 fix: block Switch Mode changes while connected AND disallow 12ch on OTA4 rates */
            uint8_t is_full = (g_elrs_rates[g_cfg.rate_idx].payload_len == OTA8_PACKET_SIZE) ? 1u : 0u;
            uint8_t max_sw  = is_full ? 2u : 1u;
            if (!g_connected && val <= max_sw) {
                g_cfg.switch_mode = val;
                g_sync_spam = 4u;
                g_rf_reconfig_req = 1u;
                g_cfg_save_req = 1u;
            }
            send_param_entry(orig, field, 0u);
        } else if (field == 4u && val < MAMBO_PWR_COUNT) {
            g_cfg.power_idx = val;
            dynpower_reset();
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 5u && val <= 1u) {
            g_cfg.dyn_power = val;
            dynpower_reset();
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 6u && val <= 1u) { /* TX Antenna (Internal / External on PE15) */
            g_cfg.tx_antenna = val;
            mambo_set_tx_antenna(val);
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 7u && val <= 1u) { /* Model Match (A3 fix: send MSP_ELRS_MODEL_ID to RX!) */
            g_cfg.model_match = val;
            if (g_connected) {
                queue_model_match_msp(val);
            } else {
                g_sync_spam = 4u;
            }
            g_cfg_save_req = 1u;
            send_param_entry(orig, field, 0u);
        } else if (field == 8u) { /* Bind */
            if (val == 1u && !g_in_binding && !is_armed()) {
                enter_binding_mode();
            } else if (val == 5u && g_in_binding) {
                exit_binding_mode();
            }
            send_param_entry(orig, field, 0u);
        } else if (field == 9u) { /* WiFi Update (A8 fix: refuse while armed) */
            if (val == 1u && !g_wifi_mode && !is_armed()) {
                rf_irqs_disable();
                sx1281_set_standby();
                g_wifi_mode = 1u;
                mambo_uart4_init();
                mambo_esp_power(1);
            } else if (val == 5u && g_wifi_mode) { /* Cancel */
                mambo_uart4_deinit();
                mambo_esp_power(0);
                g_wifi_mode = 0u;
                g_rf_reconfig_req = 1u;
            }
            send_param_entry(orig, field, 0u);
        } else if (field == 10u) { /* RX WiFi (A8 fix: require connected & disarmed + feedback) */
            if (val == 1u && !is_armed() && g_connected) {
                g_rx_wifi_req = 1u;
                g_rx_wifi_msg_ms = millis() ? millis() : 1u;
            }
            send_param_entry(orig, field, 0u);
        } else if (field == 11u) { /* Reboot -> TBS (A8 fix: ONLY on val == 1 and disarmed!) */
            if (val == 1u && !is_armed()) {
                rf_irqs_disable();
                sx1281_set_standby();
                mambo_uart4_deinit();
                mambo_esp_power(0);
                mambo_reboot_mode(0);
            }
            send_param_entry(orig, field, 0u);
        }
    } else if (type == 0x32u && total_len >= 8u) {
        /* A3 fix: FreedomTX 0x32/0x10/0x05 (set modelId) & 0x06 (query) -> reply 0x10/0x07! */
        if (f[3] == 0xEEu && f[5] == 0x10u) {
            if (f[6] == 0x05u && total_len >= 9u) {
                if (g_model_id != f[7]) {
                    g_model_id = f[7];
                    g_sync_spam = 4u;
                }
                send_model_id_ack(f[4]);
            } else if (f[6] == 0x06u) {
                send_model_id_ack(f[4]);
            } else if (f[6] == 0x01u && !is_armed()) {
                g_bind_req = 1u;
            }
        }
    }
}

static void poll_host_crsf(void) {
    uint8_t b;
    int budget = 128;
    while (budget-- > 0 && fifo_pop(&SHARED->rx_from_host, &b)) {
        if (g_rx_pos == 0u) {
            if (b == 0xC8u || b == 0xEEu || b == 0xEAu) {
                g_rx_buf[0] = b;
                g_rx_pos = 1u;
            }
        } else if (g_rx_pos == 1u) {
            if (b >= 2u && b <= 62u) {
                g_rx_buf[1] = b;
                g_rx_need = (uint32_t)b + 2u;
                g_rx_pos = 2u;
            } else if (b == 0xC8u || b == 0xEEu || b == 0xEAu) {
                /* A11 fix: do not discard a real sync byte arriving right after a false sync */
                g_rx_buf[0] = b;
                g_rx_pos = 1u;
            } else {
                g_rx_pos = 0u;
            }
        } else {
            g_rx_buf[g_rx_pos++] = b;
            if (g_rx_pos >= g_rx_need) {
                handle_crsf_frame(g_rx_buf, g_rx_need);
                g_rx_pos = 0u;
                g_rx_need = 0u;
            }
        }
    }
}

static void send_link_stats_to_host(void) {
    uint8_t p[1 + sizeof(CrsfLinkStats)];
    p[0] = 0x14u; /* CRSF_FRAMETYPE_LINK_STATISTICS */
    memcpy(&p[1], &g_link_stats, sizeof(CrsfLinkStats));
    send_crsf(p, (uint32_t)sizeof(p));
}

/* ---- Main Co-Resident ELRS Task ---- */
void elrs_main(void) {
    RadioIrqVtable *vt = SHARED->vtable;
    uint32_t (*co_wait_flag)(uint8_t, uint32_t) = 0;
    uint32_t (*co_clear_flag)(uint8_t) = 0;

    if (vt != 0) {
        vt->exti15_10_isr    = exti15_10_isr_handler;
        vt->tim13_isr        = tim13_isr_handler;
        vt->dma1_stream2_isr = 0;
        co_wait_flag         = vt->co_wait_flag;
        co_clear_flag        = vt->co_clear_flag;
    }

    tim5_init();
    mambo_esp_power(0); /* Keep ESP-12S off during normal RF flight to eliminate 2.4G noise */
    mambo_gimbal_pins_safe(); /* Lock MLX90393 CS (PE8/PD7) HIGH before SX1281 SPI2 probe */

    for (unsigned i = 0u; i < 16u; i++) g_ch_crsf[i] = CRSF_CH_MID;
    elrs_cfg_load(&g_cfg);

    if (sx1281_begin()) {
        mambo_gimbal_init();
        apply_rf_rate(g_cfg.rate_idx, 0u);
    } else {
        mambo_gimbal_init();
    }

    send_device_info(0xEAu);

    while (1) {
        mambo_gimbal_poll();
        poll_host_crsf();

        /* Clean FreedomTX Power-Off Handshake (ctrl_flags bit 1) */
        if (SHARED->ctrl_flags & (1u << 1)) {
            rf_irqs_disable();
            sx1281_set_standby();
            mambo_uart4_deinit();
            mambo_esp_power(0);
            SHARED->ctrl_flags &= ~(1u << 1);
            while (1) {
                if (co_wait_flag) {
                    co_wait_flag(SHARED->co_flags[0], 10u);
                    if (co_clear_flag) co_clear_flag(SHARED->co_flags[0]);
                } else {
                    mambo_delay_us(5000u);
                }
            }
        }

        if (g_wifi_mode) {
            if (mambo_wifi_ota_poll(&g_cfg)) {
                mambo_set_tx_antenna(g_cfg.tx_antenna);
                g_link_stats.uplink_tx_power = sx1281_pwr_idx_to_crsf(g_cfg.power_idx);
            }
        } else if (g_sx.init_ok) {
            uint32_t now = millis();

            /* Track Race mode disarmed -> armed transition (A6 fix) */
            uint8_t cur_armed = is_armed();
            if (cur_armed != g_last_armed) {
                g_last_armed = cur_armed;
                if (g_cfg.tlm_ratio == ELRS_TLM_RACE && g_connected) {
                    g_race_sync_left = cur_armed ? 2u : 0u;
                    g_sync_spam = 4u;
                }
                if (cur_armed && g_tlm_boost_state != TLM_BOOST_IDLE) {
                    g_tlm_boost_state = TLM_BOOST_IDLE;
                    g_sync_spam = 2u;
                }
            }

            /* Auto-exit binding mode after 30 bind spam packets */
            if (g_bind_req) {
                g_bind_req = 0u;
                enter_binding_mode();
            } else if (g_in_binding && g_bind_sent > 30u) {
                exit_binding_mode();
            }

            /* Handle RX WiFi MSP request via general 65B queue + Telemetry Boost (A8 fix) */
            if (g_rx_wifi_req && !g_in_binding) {
                g_rx_wifi_req = 0u;
                if (g_connected && !cur_armed) {
                    uint8_t rw = MSP_ELRS_SET_RX_WIFI_MODE;
                    if (msp_queue_push(&rw, 1u)) {
                        if (g_tlm_boost_state == TLM_BOOST_IDLE) g_tlm_boost_state = TLM_BOOST_REQ;
                        g_tlm_boost_end_ms = now + 2500u;
                        g_sync_spam = 4u;
                    }
                }
            }

            /* Pump 65B uplink MSP queue + timeout guard so g_msp_sender can never stall RC rate */
            if (!g_in_binding) {
                if (elrs_ss_is_active(&g_msp_sender)) {
                    if (!g_connected || (g_msp_start_ms != 0u && (uint32_t)(now - g_msp_start_ms) > 3000u)) {
                        elrs_ss_reset(&g_msp_sender, ELRS_MSP_MAX_PKGS);
                        g_msp_start_ms = 0u;
                    }
                } else if (g_msp_q_head != g_msp_q_tail) {
                    if (g_connected) {
                        uint8_t qlen = g_msp_q_len[g_msp_q_tail];
                        memcpy(g_msp_active_buf, g_msp_q_data[g_msp_q_tail], qlen);
                        g_msp_q_tail = (uint8_t)((g_msp_q_tail + 1u) % MSP_Q_SLOTS);
                        elrs_ss_set_data(&g_msp_sender, g_msp_active_buf, qlen);
                        g_msp_start_ms = now ? now : 1u;
                        g_next_msp = 1u;
                    } else {
                        msp_queue_clear();
                    }
                }
                if (g_tlm_boost_state != TLM_BOOST_IDLE && !elrs_ss_is_active(&g_msp_sender) &&
                    g_msp_q_head == g_msp_q_tail && (int32_t)(now - g_tlm_boost_end_ms) >= 0) {
                    g_tlm_boost_state = TLM_BOOST_IDLE;
                    g_sync_spam = 4u;
                }
            }

            /* Apply deferred config save & RF rate switch (A9 fix: keep RF link alive on 0.3ms append save!) */
            if ((g_rf_reconfig_req || g_cfg_save_req) && g_sync_spam == 0u && !g_in_binding) {
                uint8_t do_save = g_cfg_save_req;
                uint8_t do_rf   = g_rf_reconfig_req;
                g_cfg_save_req    = 0u;
                g_rf_reconfig_req = 0u;
                if (do_save) {
                    if (do_rf) {
                        rf_irqs_disable();
                        sx1281_set_fs();
                    }
                    int save_res = elrs_cfg_save(&g_cfg);
                    if (save_res == 2) {
                        do_rf = 1u; /* Rare 1-in-2048 full Sector 9 erase -> cleanly resync FHSS */
                    }
                }
                if (do_rf) {
                    apply_rf_rate(g_cfg.rate_idx, 0u);
                }
            }

            /* Connection state tracking (tx_main.cpp:910) */
            uint32_t loss_ms = ((uint32_t)g_tlm_denom * (uint32_t)g_rate->interval_us) / 200u + 2u;
            if (loss_ms < 514u) loss_ms = 514u;
            uint32_t last_tlm = g_last_tlm_ms;
            if (last_tlm != 0u && (uint32_t)(now - last_tlm) <= loss_ms) {
                g_connected = 1u;
            } else if (g_connected) {
                g_connected = 0u;
                g_model_match_ok = 1u;
                g_race_sync_left = 0u;
                g_tlm_boost_state = TLM_BOOST_IDLE;
                elrs_ss_reset(&g_msp_sender, ELRS_MSP_MAX_PKGS);
                msp_queue_clear();
            }

            /* Dynamic Power + Close-Range RX LNA Protection */
            if (!g_in_binding) {
                dynpower_update(now);
            }

            /* Send CRSF 0x3A Handset Sync to FreedomTX every 200 ms */
            if (!g_in_binding && (uint32_t)(now - g_last_otx_sync_ms) >= 200u) {
                send_handset_sync();
                g_last_otx_sync_ms = now;
            }

            /* Push CRSF 0x14 LinkStatistics every 240 ms while connected */
            if (g_connected && (uint32_t)(now - g_last_linkstats_ms) >= 240u) {
                send_link_stats_to_host();
                g_last_linkstats_ms = now;
            }

            /* Forward completed downlink CRSF telemetry frame with length & CRC8 validation (A11 fix) */
            if (g_tlm_recv.finished) {
                uint8_t flen = g_tlm_crsf_buf[1];
                if (flen >= 2u && flen <= 62u && (uint32_t)(flen + 2u) <= g_tlm_recv.offset &&
                    crsf_crc8(&g_tlm_crsf_buf[2], (uint32_t)(flen - 1u)) == g_tlm_crsf_buf[flen + 1u]) {
                    g_tlm_crsf_buf[0] = 0xC8u;
                    fifo_push_frame(&SHARED->tx_to_host, g_tlm_crsf_buf, (uint32_t)flen + 2u);
                }
                elrs_sr_unlock(&g_tlm_recv);
            }
        }

        /* Yield cleanly to FreedomTX UI / LCD / USB tasks */
        if (co_wait_flag) {
            co_wait_flag(SHARED->co_flags[0], 1u);
            if (co_clear_flag) co_clear_flag(SHARED->co_flags[0]);
        } else {
            mambo_delay_us(1000u);
        }
    }
}
