/* ExpressLRS v3.5.6 Bit-Exact Protocol Core Implementation */
#include "elrs_proto.h"

/* Official SX1280/SX1281 modulation register values (SX1280_Regs.h) */
#define SX_LORA_BW_0800         0x18u
#define SX_LORA_SF5             0x50u
#define SX_LORA_SF6             0x60u
#define SX_LORA_SF7             0x70u
#define SX_LORA_SF8             0x80u
#define SX_LORA_CR_LI_4_6       0x06u
#define SX_LORA_CR_LI_4_8       0x07u

#define SX_FLRC_BR_0_650_BW_0_6 0x86u
#define SX_FLRC_BT_1            0x10u
#define SX_FLRC_CR_1_2          0x00u

/* ExpressLRS 3.5.6 common.cpp:73-95 exact 2.4GHz SX128x air rate table */
const ElrsRateEntry g_elrs_rates[ELRS_RATE_COUNT] = {
    /* idx, flrc, enum_rate, bw, sf, cr, pre, def_tlm, hop, len, sends, int_us, toa, syncD, syncC, disc */
    { 0u, 1u, 13u, SX_FLRC_BR_0_650_BW_0_6, SX_FLRC_BT_1, SX_FLRC_CR_1_2,    32u, ELRS_TLM_1_128, 2u,  8u, 1u,  1000u,   389u,  3u, 5000u, 2500u }, /* F1000 */
    { 1u, 1u, 12u, SX_FLRC_BR_0_650_BW_0_6, SX_FLRC_BT_1, SX_FLRC_CR_1_2,    32u, ELRS_TLM_1_128, 2u,  8u, 1u,  2000u,   389u,  3u, 5000u, 2500u }, /* F500  */
    { 2u, 1u, 11u, SX_FLRC_BR_0_650_BW_0_6, SX_FLRC_BT_1, SX_FLRC_CR_1_2,    32u, ELRS_TLM_1_128, 2u,  8u, 2u,  1000u,   389u,  3u, 5000u, 2500u }, /* D500  */
    { 3u, 1u, 10u, SX_FLRC_BR_0_650_BW_0_6, SX_FLRC_BT_1, SX_FLRC_CR_1_2,    32u, ELRS_TLM_1_128, 2u,  8u, 4u,  1000u,   389u,  3u, 5000u, 2500u }, /* D250  */
    { 4u, 0u,  9u, SX_LORA_BW_0800,         SX_LORA_SF5,  SX_LORA_CR_LI_4_6, 12u, ELRS_TLM_1_128, 4u,  8u, 1u,  2000u,  1507u,  3u, 5000u, 2500u }, /* 500Hz */
    { 5u, 0u,  8u, SX_LORA_BW_0800,         SX_LORA_SF5,  SX_LORA_CR_LI_4_8, 12u, ELRS_TLM_1_128, 4u, 13u, 1u,  3003u,  2374u,  4u, 5000u, 2500u }, /* 333Hz Full */
    { 6u, 0u,  7u, SX_LORA_BW_0800,         SX_LORA_SF6,  SX_LORA_CR_LI_4_8, 14u, ELRS_TLM_1_64,  4u,  8u, 1u,  4000u,  3300u,  6u, 5000u, 3000u }, /* 250Hz */
    { 7u, 0u,  5u, SX_LORA_BW_0800,         SX_LORA_SF7,  SX_LORA_CR_LI_4_8, 12u, ELRS_TLM_1_32,  4u,  8u, 1u,  6666u,  5871u, 10u, 5000u, 3500u }, /* 150Hz */
    { 8u, 0u,  4u, SX_LORA_BW_0800,         SX_LORA_SF7,  SX_LORA_CR_LI_4_8, 12u, ELRS_TLM_1_32,  4u, 13u, 1u, 10000u,  7605u, 11u, 5000u, 3500u }, /* 100Hz Full */
    { 9u, 0u,  2u, SX_LORA_BW_0800,         SX_LORA_SF8,  SX_LORA_CR_LI_4_8, 12u, ELRS_TLM_1_16,  2u,  8u, 1u, 20000u, 10798u,  0u, 5000u, 4000u }  /* 50Hz / Bind */
};

/* ---- Compact RFC 1321 MD5 (no libc dependency) ---- */
static inline uint32_t md5_rotl(uint32_t x, uint32_t n) {
    return (x << n) | (x >> (32u - n));
}

static void md5_transform(uint32_t s[4], const uint8_t blk[64]) {
    static const uint32_t K[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
    };
    static const uint8_t R[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    uint32_t M[16];
    for (unsigned i = 0; i < 16u; i++) {
        M[i] = (uint32_t)blk[i*4u]
             | ((uint32_t)blk[i*4u + 1u] << 8)
             | ((uint32_t)blk[i*4u + 2u] << 16)
             | ((uint32_t)blk[i*4u + 3u] << 24);
    }
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
    for (unsigned i = 0; i < 64u; i++) {
        uint32_t f, g;
        if (i < 16u)      { f = (b & c) | ((~b) & d); g = i; }
        else if (i < 32u) { f = (d & b) | ((~d) & c); g = (5u * i + 1u) & 15u; }
        else if (i < 48u) { f = b ^ c ^ d;            g = (3u * i + 5u) & 15u; }
        else              { f = c ^ (b | (~d));       g = (7u * i) & 15u; }
        uint32_t tmp = d;
        d = c;
        c = b;
        b = b + md5_rotl(a + f + K[i] + M[g], R[i]);
        a = tmp;
    }
    s[0] += a; s[1] += b; s[2] += c; s[3] += d;
}

void elrs_md5(const uint8_t *msg, size_t len, uint8_t digest[16]) {
    uint32_t s[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    uint8_t blk[64];
    size_t pos = 0;
    while (len - pos >= 64u) {
        md5_transform(s, msg + pos);
        pos += 64u;
    }
    size_t rem = len - pos;
    for (size_t i = 0; i < 64u; i++) blk[i] = 0u;
    for (size_t i = 0; i < rem; i++) blk[i] = msg[pos + i];
    blk[rem] = 0x80u;
    if (rem >= 56u) {
        md5_transform(s, blk);
        for (size_t i = 0; i < 64u; i++) blk[i] = 0u;
    }
    uint64_t bitlen = (uint64_t)len * 8u;
    for (unsigned i = 0; i < 8u; i++) blk[56u + i] = (uint8_t)(bitlen >> (i * 8u));
    md5_transform(s, blk);
    for (unsigned i = 0; i < 4u; i++) {
        digest[i*4u + 0u] = (uint8_t)(s[i]);
        digest[i*4u + 1u] = (uint8_t)(s[i] >> 8);
        digest[i*4u + 2u] = (uint8_t)(s[i] >> 16);
        digest[i*4u + 3u] = (uint8_t)(s[i] >> 24);
    }
}

/* Exact match to ExpressLRS binary_configurator.py: md5('-DMY_BINDING_PHRASE="' + phrase + '"')[0:6] */
void elrs_uid_from_phrase(const char *phrase, uint8_t uid[6]) {
    static const char prefix[] = "-DMY_BINDING_PHRASE=\"";
    uint8_t buf[96];
    size_t n = 0;
    for (size_t i = 0; prefix[i] != '\0' && n < sizeof(buf) - 2u; i++) {
        buf[n++] = (uint8_t)prefix[i];
    }
    if (phrase) {
        for (size_t i = 0; phrase[i] != '\0' && n < sizeof(buf) - 1u; i++) {
            buf[n++] = (uint8_t)phrase[i];
        }
    }
    buf[n++] = (uint8_t)'"';
    uint8_t digest[16];
    elrs_md5(buf, n, digest);
    for (unsigned i = 0; i < 6u; i++) uid[i] = digest[i];
}

uint32_t elrs_uid_mac_seed(const uint8_t uid[6]) {
    return ((uint32_t)uid[2] << 24)
         + ((uint32_t)uid[3] << 16)
         + ((uint32_t)uid[4] << 8)
         + (uint32_t)(uid[5] ^ ELRS_OTA_VERSION_ID);
}

uint16_t elrs_crc_init_from_uid(const uint8_t uid[6]) {
    return (uint16_t)((((uint16_t)uid[4] << 8) | uid[5]) ^ ELRS_OTA_VERSION_ID);
}

/* ---- Exact ExpressLRS 3.5.6 PRNG & FHSS (random.cpp + FHSS.cpp) ---- */
static uint32_t s_rng_seed = 0u;

static uint16_t elrs_rng(void) {
    s_rng_seed = (214013u * s_rng_seed + 2531011u) % 2147483648u;
    return (uint16_t)(s_rng_seed >> 16);
}

void elrs_fhss_build(ElrsFhss *f, uint32_t seed) {
    const uint32_t freq_count = ELRS_FHSS_FREQ_COUNT;
    const uint8_t  sync_ch    = ELRS_FHSS_SYNC_CH;
    const uint16_t seq_count  = ELRS_FHSS_SEQ_COUNT;

    f->ptr = 0u;
    s_rng_seed = seed;

    for (uint16_t i = 0; i < seq_count; i++) {
        uint16_t m = (uint16_t)(i % freq_count);
        if (m == 0u)           f->seq[i] = sync_ch;
        else if (m == sync_ch) f->seq[i] = 0u;
        else                   f->seq[i] = (uint8_t)m;
    }

    for (uint16_t i = 0; i < seq_count; i++) {
        if ((i % freq_count) != 0u) {
            uint8_t offset = (uint8_t)((i / freq_count) * freq_count);
            uint8_t r = (uint8_t)((elrs_rng() % (freq_count - 1u)) + 1u);
            uint8_t tmp = f->seq[i];
            f->seq[i] = f->seq[offset + r];
            f->seq[offset + r] = tmp;
        }
    }
}

uint32_t elrs_fhss_initial_freq(void) {
    return ELRS_FHSS_FREQ_START + ((uint32_t)ELRS_FHSS_SYNC_CH * ELRS_FHSS_FREQ_SPREAD / ELRS_FHSS_SPREAD_SCALE);
}

uint32_t elrs_fhss_next_freq(ElrsFhss *f) {
    f->ptr = (uint8_t)((f->ptr + 1u) % ELRS_FHSS_SEQ_COUNT);
    return ELRS_FHSS_FREQ_START + ((ELRS_FHSS_FREQ_SPREAD * (uint32_t)f->seq[f->ptr]) / ELRS_FHSS_SPREAD_SCALE);
}

uint8_t elrs_fhss_on_sync(const ElrsFhss *f) {
    return (f->seq[f->ptr] == ELRS_FHSS_SYNC_CH) ? 1u : 0u;
}

/* ---- Exact ExpressLRS 3.5.6 Crc2Byte (crc.cpp) ---- */
void elrs_crc2_init(ElrsCrc2 *c, uint8_t bits, uint16_t poly) {
    if (c->bits == bits && c->poly == poly) return;
    c->bits = bits;
    c->poly = poly;
    c->bitmask = (uint16_t)((1u << bits) - 1u);
    uint16_t highbit = (uint16_t)(1u << (bits - 1u));
    for (uint16_t i = 0; i < 256u; i++) {
        uint16_t crc = (uint16_t)(i << (bits - 8u));
        for (uint8_t j = 0; j < 8u; j++) {
            crc = (uint16_t)((crc << 1) ^ ((crc & highbit) ? poly : 0u));
        }
        c->table[i] = crc;
    }
}

uint16_t elrs_crc2_calc(const ElrsCrc2 *c, const uint8_t *data, uint8_t len, uint16_t crc) {
    uint8_t sh = (uint8_t)(c->bits - 8u);
    while (len--) {
        crc = (uint16_t)((crc << 8) ^ c->table[((crc >> sh) ^ (uint16_t)(*data++)) & 0x00FFu]);
    }
    return (uint16_t)(crc & c->bitmask);
}

/* ---- Channel & Telemetry Helpers (crsf_protocol.h + common.cpp) ---- */
uint8_t elrs_tlm_ratio_to_denom(uint8_t tlm_ratio) {
    if (tlm_ratio <= ELRS_TLM_OFF) return 1u;
    if (tlm_ratio > ELRS_TLM_1_2)  return 1u;
    return (uint8_t)(1u << (8u + ELRS_TLM_OFF - tlm_ratio));
}

uint16_t elrs_opentx_to_crsf(int32_t val) {
    /* FreedomTX channelOutputs: -1024..+1024 -> 191..1792 (1000..2000us), E.Limits clamped 172..1811 */
    int32_t c = 992 + ((val * 800) / 1024);
    if (c < (int32_t)CRSF_CH_MIN) c = (int32_t)CRSF_CH_MIN;
    if (c > (int32_t)CRSF_CH_MAX) c = (int32_t)CRSF_CH_MAX;
    return (uint16_t)c;
}

static inline uint16_t elrs_fmap(uint16_t x, uint16_t in_min, uint16_t in_max, uint16_t out_min, uint16_t out_max) {
    return (uint16_t)((((uint32_t)(x - in_min) * (uint32_t)(out_max - out_min) * 2u) / (uint32_t)(in_max - in_min) + (uint32_t)out_min * 2u + 1u) / 2u);
}

static inline uint16_t crsf_to_uint10(uint32_t v) {
    if (v < CRSF_CH_MIN) v = CRSF_CH_MIN;
    if (v > CRSF_CH_MAX) v = CRSF_CH_MAX;
    return elrs_fmap((uint16_t)v, CRSF_CH_MIN, CRSF_CH_MAX, 0u, 1023u);
}

static inline uint8_t crsf_to_bit(uint32_t v) {
    return (v > CRSF_CH_MID) ? 1u : 0u;
}

static inline uint16_t crsf_to_n(uint32_t v, uint16_t cnt) {
    if (v <= CRSF_CH_1000) return 0u;
    if (v >= CRSF_CH_2000) return (uint16_t)(cnt - 1u);
    return (uint16_t)(((v - CRSF_CH_1000) * cnt) / (CRSF_CH_2000 - CRSF_CH_1000 + 1u));
}

static inline uint8_t crsf_to_switch3b(uint32_t ch) {
    const uint16_t bin_cnt = 6u;
    const uint16_t bin_sz = (CRSF_CH_MAX - CRSF_CH_MIN) / bin_cnt;
    if (ch < (CRSF_CH_MID - bin_sz / 4u) || ch > (CRSF_CH_MID + bin_sz / 4u)) {
        return (uint8_t)crsf_to_n(ch, bin_cnt);
    }
    return 7u;
}

static void pack_4x10(const uint32_t src[4], uint8_t dst[5], int use_div2) {
    dst[0] = 0u;
    unsigned shift = 0u;
    uint8_t *p = dst;
    for (unsigned ch = 0u; ch < 4u; ch++) {
        unsigned v = use_div2 ? (unsigned)(src[ch] >> 1) : (unsigned)crsf_to_uint10(src[ch]);
        *p++ |= (uint8_t)(v << shift);
        unsigned bits_left = 10u - 8u + shift;
        *p = (uint8_t)(v >> (10u - bits_left));
        shift = bits_left;
    }
}

static inline uint8_t hybrid_wide_switch_idx(uint8_t nonce) {
    return (uint8_t)(((nonce & 7u) + ((nonce >> 3) & 1u)) % 8u);
}

/* ---- Exact ExpressLRS 3.5.6 OTA Packers (OTA.cpp) ---- */
void elrs_pack_rc_ota4_wide(ElrsOtaPacket *pkt, const uint32_t ch[16],
                            uint8_t nonce, uint8_t telem_status,
                            uint8_t tlm_denom, uint8_t uplink_tx_power) {
    ElrsOtaPacket4 *o = &pkt->std;
    o->type = PACKET_TYPE_RCDATA;
    o->crcHigh = 0u;
    pack_4x10(&ch[0], o->rc.ch_raw, 0);
    o->rc.ch4 = crsf_to_bit(ch[4]);

    uint8_t telem_bit = (uint8_t)((telem_status ? 1u : 0u) << 6);
    uint8_t sw_idx = hybrid_wide_switch_idx(nonce);
    uint8_t val;
    if (sw_idx == 7u) {
        val = (uint8_t)(telem_bit | (uplink_tx_power & 0x3Fu));
    } else {
        int low_res = (tlm_denom > 1u) && (tlm_denom < 8u);
        uint16_t raw = crsf_to_n(ch[sw_idx + 1u + 4u], low_res ? 64u : 128u);
        val = low_res ? (uint8_t)((raw & 0x3Fu) | telem_bit) : (uint8_t)(raw & 0x7Fu);
    }
    o->rc.switches = val & 0x7Fu;
}

void elrs_pack_rc_ota4_hybrid(ElrsOtaPacket *pkt, const uint32_t ch[16],
                              uint8_t *next_sw_idx, uint8_t telem_status) {
    ElrsOtaPacket4 *o = &pkt->std;
    o->type = PACKET_TYPE_RCDATA;
    o->crcHigh = 0u;
    pack_4x10(&ch[0], o->rc.ch_raw, 0);
    o->rc.ch4 = crsf_to_bit(ch[4]);

    uint8_t idx = *next_sw_idx;
    uint8_t val;
    if (idx == 6u) val = (uint8_t)crsf_to_n(ch[6u + 1u + 4u], 16u);
    else           val = crsf_to_switch3b(ch[idx + 1u + 4u]);

    o->rc.switches = (uint8_t)(((telem_status ? 1u : 0u) << 6) | (idx << 3) | val) & 0x7Fu;
    *next_sw_idx = (uint8_t)((idx + 1u) % 7u);
}

void elrs_pack_rc_ota8(ElrsOtaPacket *pkt, const uint32_t ch[16],
                       uint8_t switch_mode, uint8_t *is_high_aux,
                       uint8_t telem_status, uint8_t uplink_tx_power) {
    ElrsOtaPacket8 *o = &pkt->full;
    uint8_t high_aux = (switch_mode == ELRS_SW_WIDE_OR_8CH) ? 0u : (*is_high_aux ? 1u : 0u);
    uint8_t pwr = uplink_tx_power;
    if (pwr < 1u) pwr = 1u;
    if (pwr > 8u) pwr = 8u;

    o->rc.packetType      = PACKET_TYPE_RCDATA;
    o->rc.telemetryStatus = telem_status ? 1u : 0u;
    o->rc.uplinkPower     = (uint8_t)(pwr - 1u);
    o->rc.isHighAux       = high_aux;
    o->rc.ch4             = crsf_to_bit(ch[4]);

    uint8_t src_lo, src_hi;
    if (switch_mode == ELRS_SW_HYBRID_OR_16CH) {
        src_lo = high_aux ? 8u : 0u;
        src_hi = high_aux ? 12u : 4u;
    } else {
        src_lo = 0u;
        src_hi = high_aux ? 9u : 5u;
    }
    pack_4x10(&ch[src_lo], o->rc.chLow, 1);
    pack_4x10(&ch[src_hi], o->rc.chHigh, 1);

    if (switch_mode != ELRS_SW_WIDE_OR_8CH) {
        *is_high_aux = high_aux ? 0u : 1u;
    }
}

void elrs_pack_sync(ElrsOtaPacket *pkt, uint8_t is_full_res,
                    uint8_t fhss_idx, uint8_t nonce, uint8_t rate_idx,
                    uint8_t tlm_ratio_enum, uint8_t switch_mode,
                    const uint8_t uid[6], uint8_t model_match,
                    uint8_t model_id, uint8_t in_binding) {
    for (unsigned i = 0; i < sizeof(pkt->raw); i++) pkt->raw[i] = 0u;
    ElrsOtaSync *s;
    if (is_full_res) {
        pkt->full.sync.packetType = PACKET_TYPE_SYNC;
        s = &pkt->full.sync.sync;
    } else {
        pkt->std.type = PACKET_TYPE_SYNC;
        pkt->std.crcHigh = 0u;
        s = &pkt->std.sync;
    }
    s->fhssIndex     = fhss_idx;
    s->nonce         = nonce;
    s->switchEncMode = switch_mode & 1u;
    s->newTlmRatio   = (uint8_t)(tlm_ratio_enum - ELRS_TLM_OFF) & 0x07u;
    s->rateIndex     = rate_idx & 0x0Fu;
    s->UID3          = uid[3];
    s->UID4          = uid[4];
    s->UID5          = uid[5];
    if (!in_binding && model_match) {
        s->UID5 ^= (uint8_t)((~model_id) & MODELMATCH_MASK);
    }
}

void elrs_gen_crc_ota4(ElrsOtaPacket *pkt, const ElrsCrc2 *crc14,
                       uint16_t crc_init, uint8_t switch_mode,
                       uint8_t nonce, uint8_t fhss_hop_int) {
    if (pkt->std.type == PACKET_TYPE_RCDATA && switch_mode == ELRS_SW_WIDE_OR_8CH) {
        pkt->std.crcHigh = (uint8_t)((nonce % fhss_hop_int) + 1u);
    } else {
        pkt->std.crcHigh = 0u;
    }
    uint16_t crc = elrs_crc2_calc(crc14, pkt->raw, OTA4_CRC_CALC_LEN, crc_init);
    pkt->std.crcHigh = (uint8_t)(crc >> 8);
    pkt->std.crcLow  = (uint8_t)(crc & 0xFFu);
}

void elrs_gen_crc_ota8(ElrsOtaPacket *pkt, const ElrsCrc2 *crc16, uint16_t crc_init) {
    pkt->full.crc = elrs_crc2_calc(crc16, pkt->raw, OTA8_CRC_CALC_LEN, crc_init);
}

int elrs_val_crc_ota4(ElrsOtaPacket *pkt, const ElrsCrc2 *crc14, uint16_t crc_init) {
    uint8_t saved = pkt->std.crcHigh;
    uint16_t in_crc = (uint16_t)(((uint16_t)saved << 8) | pkt->std.crcLow);
    pkt->std.crcHigh = 0u;
    uint16_t calc = elrs_crc2_calc(crc14, pkt->raw, OTA4_CRC_CALC_LEN, crc_init);
    pkt->std.crcHigh = saved;
    return (in_crc == calc) ? 1 : 0;
}

int elrs_val_crc_ota8(const ElrsOtaPacket *pkt, const ElrsCrc2 *crc16, uint16_t crc_init) {
    uint16_t calc = elrs_crc2_calc(crc16, pkt->raw, OTA8_CRC_CALC_LEN, crc_init);
    return (pkt->full.crc == calc) ? 1 : 0;
}

/* ---- StubbornSender (exact stubborn_sender.cpp) ---- */
enum { SS_IDLE = 0, SS_PENDING = 1, SS_SENDING = 2, SS_WAIT = 3, SS_RESYNC = 4, SS_RESYNC_SEND = 5 };

void elrs_ss_reset(ElrsStubbornSender *s, uint8_t max_pkg_idx) {
    s->data = 0;
    s->length = 0u;
    s->bytes_last = 0u;
    s->offset = 0u;
    s->pkg_idx = 1u;
    s->max_pkg_idx = max_pkg_idx;
    s->state = SS_IDLE;
    s->expected_confirm = 1u;
    s->wait_count = 0u;
    s->max_wait = 80u;
}

void elrs_ss_set_data(ElrsStubbornSender *s, const uint8_t *data, uint8_t len) {
    s->data = data;
    s->length = len;
    s->offset = 0u;
    s->pkg_idx = 1u;
    s->wait_count = 0u;
    s->state = (s->state == SS_IDLE) ? SS_PENDING : SS_RESYNC_SEND;
}

int elrs_ss_is_active(const ElrsStubbornSender *s) {
    return (s->state != SS_IDLE) ? 1 : 0;
}

uint8_t elrs_ss_get_payload(ElrsStubbornSender *s, uint8_t *out, uint8_t max_len) {
    uint8_t pidx = 0u;
    s->bytes_last = 0u;
    if (s->state == SS_RESYNC || s->state == SS_RESYNC_SEND) {
        pidx = s->max_pkg_idx;
    } else if (s->state == SS_PENDING || s->state == SS_SENDING) {
        s->state = SS_SENDING;
        uint8_t rem = (uint8_t)(s->length - s->offset);
        uint8_t n = (rem < max_len) ? rem : max_len;
        s->bytes_last = n;
        pidx = (s->pkg_idx > 1u && (uint8_t)(s->offset + n) >= s->length) ? 0u : s->pkg_idx;
        for (uint8_t i = 0; i < max_len; i++) {
            out[i] = (i < n && s->data) ? s->data[s->offset + i] : 0u;
        }
    }
    return pidx;
}

void elrs_ss_confirm(ElrsStubbornSender *s, uint8_t confirm_val) {
    confirm_val = confirm_val ? 1u : 0u;
    if (s->state == SS_SENDING) {
        if (confirm_val != s->expected_confirm) {
            if (++s->wait_count > s->max_wait) {
                s->expected_confirm = confirm_val ? 0u : 1u;
                s->state = SS_RESYNC;
            }
            return;
        }
        s->offset = (uint8_t)(s->offset + s->bytes_last);
        if (s->offset >= s->length) {
            s->state = (s->pkg_idx == 1u) ? SS_WAIT : SS_IDLE;
        }
        s->pkg_idx++;
        s->expected_confirm = s->expected_confirm ? 0u : 1u;
        s->wait_count = 0u;
    } else if (s->state == SS_RESYNC || s->state == SS_RESYNC_SEND || s->state == SS_WAIT) {
        if (confirm_val == s->expected_confirm) {
            s->state = (s->state == SS_RESYNC_SEND) ? SS_SENDING : SS_IDLE;
            s->expected_confirm = s->expected_confirm ? 0u : 1u;
        } else if (s->state == SS_WAIT) {
            if (++s->wait_count > s->max_wait) {
                s->expected_confirm = confirm_val ? 0u : 1u;
                s->state = SS_RESYNC;
            }
        }
    }
}

/* ---- StubbornReceiver (exact stubborn_receiver.cpp) ---- */
void elrs_sr_init(ElrsStubbornReceiver *r, uint8_t *buf, uint8_t max_len, uint8_t max_pkg_idx) {
    r->data = buf;
    r->max_len = max_len;
    r->max_pkg_idx = max_pkg_idx;
    r->offset = 0u;
    r->pkg_idx = 1u;
    r->confirm = 0u;
    r->finished = 0u;
}

void elrs_sr_receive(ElrsStubbornReceiver *r, uint8_t pkg_idx, const uint8_t *data, uint8_t len) {
    if (pkg_idx == r->max_pkg_idx) {
        r->confirm ^= 1u;
        r->pkg_idx = 1u;
        r->offset = 0u;
        r->finished = 0u;
        return;
    }
    if (r->finished) return;

    int accept = 0;
    if (pkg_idx == 0u && r->pkg_idx > 1u) {
        accept = 1;
        r->finished = 1u;
    } else if (pkg_idx == r->pkg_idx) {
        accept = 1;
    } else if (pkg_idx == 1u && r->pkg_idx > 1u) {
        r->pkg_idx = 1u;
        r->offset = 0u;
        accept = 1;
    }

    if (accept && r->data) {
        uint8_t room = (r->offset < r->max_len) ? (uint8_t)(r->max_len - r->offset) : 0u;
        uint8_t n = (len < room) ? len : room;
        for (uint8_t i = 0; i < n; i++) r->data[r->offset + i] = data[i];
        r->offset = (uint8_t)(r->offset + n);
        r->pkg_idx++;
        r->confirm ^= 1u;
    }
}

void elrs_sr_unlock(ElrsStubbornReceiver *r) {
    if (r->finished) {
        r->pkg_idx = 1u;
        r->offset = 0u;
        r->finished = 0u;
    }
}

/* ---- Rolling 25-packet Link Quality (official ExpressLRS TX LQCALC<25>) ---- */
void elrs_lq_reset(ElrsLqCalc *l) {
    l->bits[0] = l->bits[1] = l->bits[2] = l->bits[3] = 0u;
    l->idx = 0u;
    l->count = 1u;
    l->lq_val = 0u;
    l->cur_set = 0u;
}

void elrs_lq_add(ElrsLqCalc *l) {
    if (l->cur_set) return;
    l->bits[l->idx >> 5] |= (1u << (l->idx & 31u));
    l->lq_val++;
    l->cur_set = 1u;
}

void elrs_lq_inc(ElrsLqCalc *l) {
    l->idx = (uint8_t)((l->idx + 1u) % ELRS_LQ_WINDOW);
    uint32_t mask = 1u << (l->idx & 31u);
    if (l->bits[l->idx >> 5] & mask) {
        l->bits[l->idx >> 5] &= ~mask;
        if (l->lq_val > 0u) l->lq_val--;
    }
    if (l->count < ELRS_LQ_WINDOW) l->count++;
    l->cur_set = 0u;
}

uint8_t elrs_lq_get(const ElrsLqCalc *l) {
    return (uint8_t)(((uint32_t)l->lq_val * 100u) / (uint32_t)l->count);
}
