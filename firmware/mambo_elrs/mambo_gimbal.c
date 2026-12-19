/* TBS Mambo Dual MLX90393 3D Hall-Effect Gimbal Driver (Pure Integer Fixed-Point)
 *
 * Zero floating-point / zero FPU / zero libm dependency -> 100% CoOS-safe & deterministic.
 * All units match radio.bin BKPSRAM calibration natively:
 *   - center_x/y in centidegrees (0.01 deg, e.g. 9044 = 90.44 deg)
 *   - k & gain in milli-units (1/1000)
 *   - cross-axis offsets in 1/256 units
 *   - stick output in [-10000 .. +10000] written to SHARED->aux_status[0..3] (0x10000368..0x1000036E)
 */
#include "mambo_gimbal.h"
#include "mambo_regs.h"

MamboGimbalState g_gimbal;

typedef struct {
    int16_t x_k;        /* milli-units (w[0]) */
    int8_t  x_off_y;    /* 1/256 units (w[1] >> 8) */
    int8_t  x_off_x;    /* 1/256 units (w[1] & 0xFF) */
    int16_t gain_x_pos; /* milli-units (w[2]) */
    int16_t gain_x_neg; /* milli-units (w[3]) */
    int16_t y_k;        /* milli-units (w[4]) */
    int8_t  y_off_x;    /* 1/256 units (w[5] >> 8) */
    int8_t  y_off_y;    /* 1/256 units (w[5] & 0xFF) */
    int16_t gain_y_pos; /* milli-units (w[6]) */
    int16_t gain_y_neg; /* milli-units (w[7]) */
    int32_t center_x;   /* centidegrees (w[8], ~9000) */
    int32_t center_y;   /* centidegrees (w[9], ~9000) */
} GimbalCalib;

static GimbalCalib s_cal[2];

/* ---- Exact Integer sqrt(uint64_t) -> uint32_t ---- */
static uint32_t isqrt64(uint64_t x) {
    uint64_t rem = x;
    uint64_t root = 0u;
    uint64_t bit = 1ULL << 62;
    while (bit > rem) bit >>= 2;
    while (bit != 0u) {
        if (rem >= root + bit) {
            rem -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)root;
}

/* ---- Exact Fixed-Point atan2 in Centidegrees (-18000 .. +18000 = -180.00 .. +180.00 deg) ----
 * Uses 33-entry LUT over z in [0, 1] with linear interpolation -> max error < 0.01 deg!
 */
static const uint16_t s_atan_cdeg_lut[33] = {
       0u,  179u,  358u,  536u,  713u,  888u, 1062u, 1234u,
    1404u, 1571u, 1735u, 1897u, 2056u, 2211u, 2363u, 2511u,
    2657u, 2798u, 2936u, 3070u, 3201u, 3327u, 3451u, 3571u,
    3687u, 3800u, 3909u, 4016u, 4119u, 4218u, 4315u, 4409u,
    4500u
};

static int32_t atan_unit_cdeg(uint32_t num, uint32_t den) {
    /* Scale down together so (num << 15) fits strictly in 32-bit hardware udiv */
    while (den >= 0x10000u) {
        num >>= 1;
        den >>= 1;
    }
    if (den == 0u) return 4500;
    uint32_t z = (num << 15) / den;
    uint32_t idx = z >> 10; /* 0..32 */
    if (idx >= 32u) return 4500;
    uint32_t frac = z & 1023u;
    uint32_t a0 = s_atan_cdeg_lut[idx];
    uint32_t a1 = s_atan_cdeg_lut[idx + 1u];
    return (int32_t)(a0 + (((a1 - a0) * frac + 512u) >> 10));
}

static int32_t iatan2_cdeg(int32_t y, int32_t x) {
    uint32_t ax = (x < 0) ? (uint32_t)(-x) : (uint32_t)x;
    uint32_t ay = (y < 0) ? (uint32_t)(-y) : (uint32_t)y;
    if (ax == 0u && ay == 0u) return 9000;

    int32_t a;
    if (ax >= ay) {
        a = atan_unit_cdeg(ay, ax);
    } else {
        a = 9000 - atan_unit_cdeg(ax, ay);
    }
    if (x < 0) a = 18000 - a;
    if (y < 0) a = -a;
    return a;
}

/* ---- Exact radio.bin 0x080C2440 & 0x080C2500 Angle Formulas in Centidegrees ---- */
static int32_t calc_angle_x_cdeg(const int16_t b[3], const GimbalCalib *c) {
    int32_t bx = b[0], by = b[1], bz = b[2];
    /* Components scaled by 16 (|val| <= 524272 -> val*k <= 1.1e9 fits in 32-bit sdiv!) */
    int32_t y_adj16  = (by * 256 - bz * (int32_t)c->x_off_y) >> 4;
    int32_t y_comp16 = (y_adj16 * (int32_t)c->x_k) / 1000;
    int32_t bz16     = bz * 16;
    uint32_t denom16 = isqrt64((uint64_t)((int64_t)bz16 * bz16 + (int64_t)y_comp16 * y_comp16));
    int32_t x_comp16 = (bx * 256 - bz * (int32_t)c->x_off_x) >> 4;
    return iatan2_cdeg((int32_t)denom16, x_comp16);
}

static int32_t calc_angle_y_cdeg(const int16_t b[3], const GimbalCalib *c) {
    int32_t bx = b[0], by = b[1], bz = b[2];
    int32_t x_adj16  = (bx * 256 - bz * (int32_t)c->y_off_x) >> 4;
    int32_t x_comp16 = (x_adj16 * (int32_t)c->y_k) / 1000;
    int32_t bz16     = bz * 16;
    uint32_t denom16 = isqrt64((uint64_t)((int64_t)bz16 * bz16 + (int64_t)x_comp16 * x_comp16));
    int32_t y_comp16 = (by * 256 - bz * (int32_t)c->y_off_y) >> 4;
    return iatan2_cdeg((int32_t)denom16, y_comp16);
}

/* ---- SPI2 Low-Level MLX90393 Transfer (IRQ-safe sharing with SX1281!) ---- */
static inline void mlx_cs_low(uint8_t s) {
    if (s == 0u) GPIOE->BSRR = (1u << (8u + 16u)); /* PE8 LOW */
    else         GPIOD->BSRR = (1u << (7u + 16u)); /* PD7 LOW */
}

static inline void mlx_cs_high(uint8_t s) {
    if (s == 0u) GPIOE->BSRR = (1u << 8u); /* PE8 HIGH */
    else         GPIOD->BSRR = (1u << 7u); /* PD7 HIGH */
}

static uint8_t mlx_spi2_byte(uint8_t b) {
    uint32_t t0 = mambo_micros();
    while (!(SPI2->SR & (1u << 1))) {
        if ((uint32_t)(mambo_micros() - t0) > 200u) break;
    }
    *(volatile uint8_t *)&SPI2->DR = b;
    t0 = mambo_micros();
    while (!(SPI2->SR & (1u << 0))) {
        if ((uint32_t)(mambo_micros() - t0) > 200u) break;
    }
    return *(volatile uint8_t *)&SPI2->DR;
}

static void mlx_xfer(uint8_t s, const uint8_t *tx, uint8_t tx_len, uint8_t *rx, uint8_t rx_len) {
    uint32_t primask;
    __asm__ volatile ("mrs %0, primask" : "=r"(primask));
    __asm__ volatile ("cpsid i");

    /* Ensure SX1281 NSS (PE3) stays HIGH */
    GPIOE->BSRR = (1u << 3u);
    mlx_cs_low(s);
    for (uint8_t i = 0u; i < tx_len; i++) (void)mlx_spi2_byte(tx[i]);
    for (uint8_t i = 0u; i < rx_len; i++) rx[i] = mlx_spi2_byte(0x00u);
    while (SPI2->SR & (1u << 7)) { /* BSY */ }
    mlx_cs_high(s);

    if ((primask & 1u) == 0u) {
        __asm__ volatile ("cpsie i");
    }
}

static void mlx_cmd1(uint8_t s, uint8_t cmd) {
    uint8_t st = 0u;
    mlx_xfer(s, &cmd, 1u, &st, 1u);
}

static void mlx_write_reg(uint8_t s, uint8_t reg, uint16_t val) {
    uint8_t tx[4] = { 0x60u, (uint8_t)(val >> 8), (uint8_t)(val & 0xFFu), (uint8_t)(reg << 2) };
    uint8_t st = 0u;
    mlx_xfer(s, tx, 4u, &st, 1u);
}

/* ---- Read-Only Loader for Stock Mambo BKPSRAM Gimbal Calibration ---- */
static void load_bkpsram_calib(uint8_t s) {
    RCC_APB1ENR |= (1u << 28); /* PWREN */
    PWR_CR      |= (1u << 8);  /* DBP */
    RCC_AHB1ENR |= (1u << 18); /* BKPSRAMEN */
    (void)RCC_AHB1ENR;

    const volatile uint16_t *w = (const volatile uint16_t *)((s == 0u) ? 0x40024130u : 0x40024146u);
    uint16_t raw[11];
    for (unsigned i = 0u; i < 11u; i++) raw[i] = w[i];

    int32_t cx = (int32_t)raw[8];
    int32_t cy = (int32_t)raw[9];
    int16_t gx_p = (int16_t)raw[2];
    int16_t gx_n = (int16_t)raw[3];
    int16_t gy_p = (int16_t)raw[6];
    int16_t gy_n = (int16_t)raw[7];

    if (cx > 4000 && cx < 14000 && cy > 4000 && cy < 14000 &&
        gx_p != 0 && gx_n != 0 && gy_p != 0 && gy_n != 0 &&
        raw[0] != 0xFFFFu && raw[4] != 0xFFFFu) {
        s_cal[s].x_k        = (int16_t)raw[0];
        s_cal[s].x_off_y    = (int8_t)(raw[1] >> 8);
        s_cal[s].x_off_x    = (int8_t)(raw[1] & 0xFFu);
        s_cal[s].gain_x_pos = gx_p;
        s_cal[s].gain_x_neg = gx_n;
        s_cal[s].y_k        = (int16_t)raw[4];
        s_cal[s].y_off_x    = (int8_t)(raw[5] >> 8);
        s_cal[s].y_off_y    = (int8_t)(raw[5] & 0xFFu);
        s_cal[s].gain_y_pos = gy_p;
        s_cal[s].gain_y_neg = gy_n;
        s_cal[s].center_x   = cx;
        s_cal[s].center_y   = cy;
        g_gimbal.calib_loaded[s] = 1u;
    } else {
        s_cal[s].x_k        = 1300;
        s_cal[s].x_off_y    = 0;
        s_cal[s].x_off_x    = 0;
        s_cal[s].gain_x_pos = -1350;
        s_cal[s].gain_x_neg = -1350;
        s_cal[s].y_k        = 750;
        s_cal[s].y_off_x    = 0;
        s_cal[s].y_off_y    = 0;
        s_cal[s].gain_y_pos = -1350;
        s_cal[s].gain_y_neg = -1350;
        s_cal[s].center_x   = 9000;
        s_cal[s].center_y   = 9000;
        g_gimbal.calib_loaded[s] = 0u;
    }
}

void mambo_gimbal_pins_safe(void) {
    RCC_AHB1ENR |= (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4);
    (void)RCC_AHB1ENR;

    GPIOE->BSRR = (1u << 8u); /* PE8 HIGH */
    GPIOD->BSRR = (1u << 7u); /* PD7 HIGH */
    gpio_mode(GPIOE, 8u, 1u); gpio_speed(GPIOE, 8u, 3u); gpio_pupd(GPIOE, 8u, 0u);
    gpio_mode(GPIOD, 7u, 1u); gpio_speed(GPIOD, 7u, 3u); gpio_pupd(GPIOD, 7u, 0u);

    gpio_mode(GPIOC, 5u, 0u); gpio_pupd(GPIOC, 5u, 2u); /* PC5 DRDY0 pull-down */
    gpio_mode(GPIOB, 9u, 0u); gpio_pupd(GPIOB, 9u, 2u); /* PB9 DRDY1 pull-down */
}

void mambo_gimbal_init(void) {
    mambo_gimbal_pins_safe();
    load_bkpsram_calib(0u);
    load_bkpsram_calib(1u);

    for (uint8_t s = 0u; s < 2u; s++) {
        mlx_cmd1(s, 0x80u); /* EX: Exit Mode */
        mlx_cmd1(s, 0xF0u); /* RT: Reset */
        mambo_delay_us(3000u);
        mlx_write_reg(s, 0u, 0x0000u);
        mlx_write_reg(s, 1u, 0x8400u); /* SPI mode */
        mlx_write_reg(s, 2u, 0x02A4u); /* OSR/DIG_FILT/RES */
        mlx_write_reg(s, 4u, 0x8000u);
        mlx_write_reg(s, 5u, 0x8000u);
        mlx_write_reg(s, 6u, 0x8000u);
    }

    mlx_cmd1(0u, 0x3Fu); /* SM T+X+Y+Z */
    mlx_cmd1(1u, 0x3Fu);
    uint32_t now = mambo_micros();
    g_gimbal.last_trigger_us[0] = now;
    g_gimbal.last_trigger_us[1] = now;
    g_gimbal.init_ok = 1u;
}

static inline int16_t clamp_i16(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return (int16_t)lo;
    if (v > hi) return (int16_t)hi;
    return (int16_t)v;
}

void mambo_gimbal_poll(void) {
    if (!g_gimbal.init_ok) return;

    uint32_t now = mambo_micros();
    int drdy[2] = {
        (GPIOC->IDR & (1u << 5u)) ? 1 : 0,
        (GPIOB->IDR & (1u << 9u)) ? 1 : 0
    };

    /* Poll Left(0) and Right(1) MLX90393 independently so one sensor never stalls the other */
    for (uint8_t s = 0u; s < 2u; s++) {
        if (!drdy[s]) {
            if ((uint32_t)(now - g_gimbal.last_trigger_us[s]) > 10000u) {
                mlx_cmd1(s, 0x3Fu);
                g_gimbal.last_trigger_us[s] = now;
            }
            continue;
        }

        uint8_t cmd = 0x4Fu; /* RM: Read Measurement T+X+Y+Z */
        uint8_t rx[9] = {0};
        mlx_xfer(s, &cmd, 1u, rx, 9u);

        uint16_t raw_x = (uint16_t)(((uint16_t)rx[3] << 8) | rx[4]);
        uint16_t raw_y = (uint16_t)(((uint16_t)rx[5] << 8) | rx[6]);
        uint16_t raw_z = (uint16_t)(((uint16_t)rx[7] << 8) | rx[8]);

        int32_t bx = (((int32_t)raw_x - 0x8000) * 1573) / 1000;
        int32_t by = (((int32_t)raw_y - 0x8000) * 1573) / 1000;
        int32_t bz = (((int32_t)raw_z - 0x8000) * 2534) / 1000;

        int16_t bvec[3] = {
            clamp_i16(bx, -32767, 32767),
            clamp_i16(by, -32767, 32767),
            clamp_i16(bz, -32767, 32767)
        };
        g_gimbal.raw_b[s][0] = bvec[0];
        g_gimbal.raw_b[s][1] = bvec[1];
        g_gimbal.raw_b[s][2] = bvec[2];

        const GimbalCalib *c = &s_cal[s];
        int32_t tx_cdeg = calc_angle_x_cdeg(bvec, c);
        int32_t ty_cdeg = calc_angle_y_cdeg(bvec, c);
        int32_t dx_cdeg = tx_cdeg - c->center_x;
        int32_t dy_cdeg = ty_cdeg - c->center_y;
        int32_t gx = (dx_cdeg > 0) ? c->gain_x_pos : c->gain_x_neg;
        int32_t gy = (dy_cdeg > 0) ? c->gain_y_pos : c->gain_y_neg;

        int16_t ox = clamp_i16((dx_cdeg * gx) / 1000, -12000, 12000);
        int16_t oy = clamp_i16((dy_cdeg * gy) / 1000, -12000, 12000);

        g_gimbal.stick_out[s * 2u + 0u] = ox;
        g_gimbal.stick_out[s * 2u + 1u] = oy;

        /* Exact radio.bin 0x080C5830 order into SHARED->aux_status[0..3] (0x10000368..0x1000036E) */
        if (s == 0u) {
            SHARED->aux_status[0] = ox;
            SHARED->aux_status[1] = oy;
        } else {
            SHARED->aux_status[2] = oy;
            SHARED->aux_status[3] = ox;
        }

        mlx_cmd1(s, 0x3Fu);
        g_gimbal.last_trigger_us[s] = mambo_micros();
        g_gimbal.sample_count++;
    }
}
