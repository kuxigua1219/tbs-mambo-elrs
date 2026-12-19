/* ExpressLRS v3.5.6 Bit-Exact Protocol Core (2.4 GHz SX1280/SX1281)
 *
 * Portable C11 module: compiles identically for Cortex-M4 target AND host unit tests.
 * Matches ExpressLRS v3.5.6 (OTA_VERSION_ID = 3, ISM2G4 80-ch FHSS, CRC14/CRC16,
 * OTA4 Wide/Hybrid & OTA8 8ch/16ch/12ch, Sync, StubbornSender/Receiver, MD5 UID).
 */
#ifndef ELRS_PROTO_H
#define ELRS_PROTO_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ELRS_OTA_VERSION_ID     3u
#define ELRS_UID_LEN            6u
#define ELRS_NUM_CHANNELS       16u

/* CRSF channel value definitions (crsf_protocol.h) */
#define CRSF_CH_MIN             172u
#define CRSF_CH_1000            191u
#define CRSF_CH_MID             992u
#define CRSF_CH_2000            1792u
#define CRSF_CH_MAX             1811u

/* OTA packet sizes and types (OTA.h) */
#define OTA4_PACKET_SIZE        8u
#define OTA4_CRC_CALC_LEN       7u
#define OTA8_PACKET_SIZE        13u
#define OTA8_CRC_CALC_LEN       11u

#define PACKET_TYPE_RCDATA      0u
#define PACKET_TYPE_MSPDATA     1u
#define PACKET_TYPE_SYNC        2u
#define PACKET_TYPE_TLM         3u

#define ELRS_CRC14_POLY         0x2E57u
#define ELRS_CRC16_POLY         0x3D65u
#define MODELMATCH_MASK         0x3Fu

/* Telemetry / MSP constants (telemetry_protocol.h / msptypes.h) */
#define ELRS_TLM_TYPE_LINK      0x01u
#define ELRS_TLM_TYPE_DATA      0x02u
#define ELRS4_TLM_MAX_PKGS      (255u >> 2) /* 63 */
#define ELRS8_TLM_MAX_PKGS      (255u >> 3) /* 31 */
#define ELRS4_MSP_BYTES         5u
#define ELRS8_MSP_BYTES         10u
#define ELRS_MSP_MAX_PKGS       ((65u / 5u) + 1u) /* 14 */
#define ELRS_MSP_BUF_MAX        68u
#define ELRS_LQ_WINDOW          25u /* Official ExpressLRS TX LQCALC<25> */

#define MSP_ELRS_BIND               0x09u
#define MSP_ELRS_MODEL_ID           0x0Au
#define MSP_ELRS_SET_RX_WIFI_MODE   0x0Eu
#define MSP_SET_RX_CONFIG           45u

/* ISM2G4 FHSS constants (SX1280, XTAL=52MHz, step=52e6/2^18=198.3642578125 Hz) */
#define ELRS_FHSS_FREQ_START    12100970u /* (uint32_t)(2400400000.0 / FREQ_STEP) = 12100970.491 */
#define ELRS_FHSS_FREQ_STOP     12499227u /* (uint32_t)(2479400000.0 / FREQ_STEP) = 12499227.581 */
#define ELRS_FHSS_FREQ_COUNT    80u
#define ELRS_FHSS_SYNC_CH       41u       /* (80 / 2) + 1 */
#define ELRS_FHSS_SPREAD_SCALE  256u
#define ELRS_FHSS_FREQ_SPREAD   1290554u  /* (12499227 - 12100970) * 256 / 79 */
#define ELRS_FHSS_SEQ_COUNT     240u      /* (256 / 80) * 80 */

/* Switch modes (OtaSwitchMode_e) */
typedef enum {
    ELRS_SW_WIDE_OR_8CH   = 0,
    ELRS_SW_HYBRID_OR_16CH = 1,
    ELRS_SW_12CH          = 2
} ElrsSwitchMode;

/* Telemetry ratios (expresslrs_tlm_ratio_e) */
typedef enum {
    ELRS_TLM_STD      = 0,
    ELRS_TLM_OFF      = 1,
    ELRS_TLM_1_128    = 2,
    ELRS_TLM_1_64     = 3,
    ELRS_TLM_1_32     = 4,
    ELRS_TLM_1_16     = 5,
    ELRS_TLM_1_8      = 6,
    ELRS_TLM_1_4      = 7,
    ELRS_TLM_1_2      = 8,
    ELRS_TLM_RACE     = 9
} ElrsTlmRatio;

/* Official ExpressLRS 3.5.6 SX1280 rate table (index 0..9 matches common.cpp) */
#define ELRS_RATE_COUNT     10u
#define ELRS_RATE_IDX_BIND  9u  /* 50Hz LoRa */
#define ELRS_RATE_IDX_250   6u  /* 250Hz LoRa (default) */

typedef struct {
    uint8_t  index;         /* 0..9 (sent in OTA_Sync_s.rateIndex) */
    uint8_t  is_flrc;       /* 0 = LoRa, 1 = FLRC */
    uint8_t  enum_rate;     /* expresslrs_RFrates_e (reported in CRSF 0x14 rf_Mode) */
    uint8_t  bw;            /* SX1280 LoRa BW or FLRC BR/BW */
    uint8_t  sf;            /* SX1280 LoRa SF or FLRC BT */
    uint8_t  cr;            /* SX1280 LoRa CR or FLRC CR */
    uint8_t  preamble_len;
    uint8_t  default_tlm;   /* ElrsTlmRatio */
    uint8_t  fhss_hop_int;  /* FHSShopInterval */
    uint8_t  payload_len;   /* 8 or 13 */
    uint8_t  num_sends;     /* 1, 2, or 4 (DVDA) */
    uint16_t interval_us;   /* 1000..20000 us */
    uint16_t toa_us;
    uint16_t sync_int_disconn_ms;
    uint16_t sync_int_conn_ms;
    uint16_t disconn_timeout_ms;
} ElrsRateEntry;

extern const ElrsRateEntry g_elrs_rates[ELRS_RATE_COUNT];

/* Packed OTA structures (exact bitfields matching ExpressLRS 3.5.6 OTA.h) */
typedef struct __attribute__((packed)) {
    uint8_t fhssIndex;
    uint8_t nonce;
    uint8_t switchEncMode : 1;
    uint8_t newTlmRatio   : 3;
    uint8_t rateIndex     : 4;
    uint8_t UID3;
    uint8_t UID4;
    uint8_t UID5;
} ElrsOtaSync;

typedef struct __attribute__((packed)) {
    uint8_t uplink_RSSI_1 : 7;
    uint8_t antenna       : 1;
    uint8_t uplink_RSSI_2 : 7;
    uint8_t modelMatch    : 1;
    uint8_t lq            : 7;
    uint8_t mspConfirm    : 1;
    int8_t  SNR;
} ElrsOtaLinkStats;

typedef struct __attribute__((packed)) {
    uint8_t type    : 2;
    uint8_t crcHigh : 6;
    union {
        struct __attribute__((packed)) {
            uint8_t ch_raw[5];
            uint8_t switches : 7;
            uint8_t ch4      : 1;
        } rc;
        struct __attribute__((packed)) {
            uint8_t packageIndex : 7;
            uint8_t tlmFlag      : 1;
            uint8_t payload[5];
        } msp_ul;
        ElrsOtaSync sync;
        struct __attribute__((packed)) {
            uint8_t type         : 2;
            uint8_t packageIndex : 6;
            union {
                struct __attribute__((packed)) {
                    ElrsOtaLinkStats stats;
                    uint8_t free_b;
                } ul_link_stats;
                uint8_t payload[5];
            };
        } tlm_dl;
    };
    uint8_t crcLow;
} ElrsOtaPacket4;

typedef struct __attribute__((packed)) {
    union {
        struct __attribute__((packed)) {
            uint8_t packetType      : 2;
            uint8_t telemetryStatus : 1;
            uint8_t uplinkPower     : 3;
            uint8_t isHighAux       : 1;
            uint8_t ch4             : 1;
            uint8_t chLow[5];
            uint8_t chHigh[5];
        } rc;
        struct __attribute__((packed)) {
            uint8_t packetType   : 2;
            uint8_t packageIndex : 5;
            uint8_t tlmFlag      : 1;
            uint8_t payload[10];
        } msp_ul;
        struct __attribute__((packed)) {
            uint8_t     packetType;
            ElrsOtaSync sync;
            uint8_t     free_b[4];
        } sync;
        struct __attribute__((packed)) {
            uint8_t packetType        : 2;
            uint8_t containsLinkStats : 1;
            uint8_t packageIndex      : 5;
            union {
                struct __attribute__((packed)) {
                    ElrsOtaLinkStats stats;
                    uint8_t payload[6];
                } ul_link_stats;
                uint8_t payload[10];
            };
        } tlm_dl;
    };
    uint16_t crc;
} ElrsOtaPacket8;

typedef union __attribute__((packed)) {
    ElrsOtaPacket4 std;
    ElrsOtaPacket8 full;
    uint8_t        raw[13];
} ElrsOtaPacket;

_Static_assert(sizeof(ElrsOtaPacket4) == OTA4_PACKET_SIZE, "OTA4 size must be 8");
_Static_assert(sizeof(ElrsOtaPacket8) == OTA8_PACKET_SIZE, "OTA8 size must be 13");
_Static_assert(sizeof(ElrsOtaSync)    == 6u,               "OTA_Sync_s size must be 6");

/* CRC2Byte state (supports CRC14 and CRC16) */
typedef struct {
    uint16_t table[256];
    uint16_t poly;
    uint16_t bitmask;
    uint8_t  bits;
} ElrsCrc2;

/* FHSS state */
typedef struct {
    uint8_t seq[256];
    volatile uint8_t ptr;
} ElrsFhss;

/* StubbornSender state (exact ExpressLRS 3.5.6) */
typedef struct {
    const uint8_t *data;
    uint8_t length;
    uint8_t bytes_last;
    uint8_t offset;
    uint8_t pkg_idx;
    uint8_t max_pkg_idx;
    uint8_t state;      /* 0=IDLE, 1=PENDING, 2=SENDING, 3=WAIT, 4=RESYNC, 5=RESYNC_THEN_SEND */
    uint8_t expected_confirm;
    uint16_t wait_count;
    uint16_t max_wait;
} ElrsStubbornSender;

/* StubbornReceiver state (exact ExpressLRS 3.5.6) */
typedef struct {
    uint8_t *data;
    uint8_t max_len;
    uint8_t offset;
    uint8_t pkg_idx;
    uint8_t max_pkg_idx;
    volatile uint8_t confirm;
    volatile uint8_t finished;
} ElrsStubbornReceiver;

/* Rolling 100-packet Link Quality calculator */
typedef struct {
    uint32_t bits[4]; /* 128 bits, uses 0..99 */
    uint8_t  idx;
    uint8_t  count;
    uint8_t  lq_val;
    uint8_t  cur_set;
} ElrsLqCalc;

/* ---- Public API ---- */
void     elrs_md5(const uint8_t *msg, size_t len, uint8_t digest[16]);
void     elrs_uid_from_phrase(const char *phrase, uint8_t uid[6]);
uint32_t elrs_uid_mac_seed(const uint8_t uid[6]);
uint16_t elrs_crc_init_from_uid(const uint8_t uid[6]);

void     elrs_fhss_build(ElrsFhss *f, uint32_t seed);
uint32_t elrs_fhss_initial_freq(void);
uint32_t elrs_fhss_next_freq(ElrsFhss *f);
uint8_t  elrs_fhss_on_sync(const ElrsFhss *f);

void     elrs_crc2_init(ElrsCrc2 *c, uint8_t bits, uint16_t poly);
uint16_t elrs_crc2_calc(const ElrsCrc2 *c, const uint8_t *data, uint8_t len, uint16_t init);

uint8_t  elrs_tlm_ratio_to_denom(uint8_t tlm_ratio);
uint16_t elrs_opentx_to_crsf(int32_t val);

void     elrs_pack_rc_ota4_wide(ElrsOtaPacket *pkt, const uint32_t ch[16],
                                uint8_t nonce, uint8_t telem_status,
                                uint8_t tlm_denom, uint8_t uplink_tx_power);
void     elrs_pack_rc_ota4_hybrid(ElrsOtaPacket *pkt, const uint32_t ch[16],
                                  uint8_t *next_sw_idx, uint8_t telem_status);
void     elrs_pack_rc_ota8(ElrsOtaPacket *pkt, const uint32_t ch[16],
                           uint8_t switch_mode, uint8_t *is_high_aux,
                           uint8_t telem_status, uint8_t uplink_tx_power);

void     elrs_pack_sync(ElrsOtaPacket *pkt, uint8_t is_full_res,
                        uint8_t fhss_idx, uint8_t nonce, uint8_t rate_idx,
                        uint8_t tlm_ratio_enum, uint8_t switch_mode,
                        const uint8_t uid[6], uint8_t model_match,
                        uint8_t model_id, uint8_t in_binding);

void     elrs_gen_crc_ota4(ElrsOtaPacket *pkt, const ElrsCrc2 *crc14,
                           uint16_t crc_init, uint8_t switch_mode,
                           uint8_t nonce, uint8_t fhss_hop_int);
void     elrs_gen_crc_ota8(ElrsOtaPacket *pkt, const ElrsCrc2 *crc16, uint16_t crc_init);
int      elrs_val_crc_ota4(ElrsOtaPacket *pkt, const ElrsCrc2 *crc14, uint16_t crc_init);
int      elrs_val_crc_ota8(const ElrsOtaPacket *pkt, const ElrsCrc2 *crc16, uint16_t crc_init);

/* StubbornSender / StubbornReceiver / LQ */
void     elrs_ss_reset(ElrsStubbornSender *s, uint8_t max_pkg_idx);
void     elrs_ss_set_data(ElrsStubbornSender *s, const uint8_t *data, uint8_t len);
int      elrs_ss_is_active(const ElrsStubbornSender *s);
uint8_t  elrs_ss_get_payload(ElrsStubbornSender *s, uint8_t *out, uint8_t max_len);
void     elrs_ss_confirm(ElrsStubbornSender *s, uint8_t confirm_val);

void     elrs_sr_init(ElrsStubbornReceiver *r, uint8_t *buf, uint8_t max_len, uint8_t max_pkg_idx);
void     elrs_sr_receive(ElrsStubbornReceiver *r, uint8_t pkg_idx, const uint8_t *data, uint8_t len);
void     elrs_sr_unlock(ElrsStubbornReceiver *r);

void     elrs_lq_reset(ElrsLqCalc *l);
void     elrs_lq_add(ElrsLqCalc *l);
void     elrs_lq_inc(ElrsLqCalc *l);
uint8_t  elrs_lq_get(const ElrsLqCalc *l);

#ifdef __cplusplus
}
#endif

#endif /* ELRS_PROTO_H */
