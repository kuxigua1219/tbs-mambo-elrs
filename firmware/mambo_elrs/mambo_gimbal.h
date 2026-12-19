/* TBS Mambo Dual MLX90393 3D Hall-Effect Gimbal Driver (SPI2)
 *
 * Verified from radio.bin (0x080C2440..0x080C2E60 & 0x080C5830) and FreedomTX anaIn() (0x0802E104):
 *   - Shares SPI2 (PB10 SCK / PC2 MISO / PC3 MOSI, Mode 0) with SX1281; SPI transactions run
 *     under brief IRQ-mask critical section (~16 us) identically to stock radio.bin.
 *   - Sensor 0 (Left Gimbal):  CS = PE8 (active LOW), DRDY = PC5 (active HIGH)
 *   - Sensor 1 (Right Gimbal): CS = PD7 (active LOW), DRDY = PB9 (active HIGH)
 *   - Reads existing factory/user calibration read-only from BKPSRAM (0x40024130 & 0x40024146)
 *     and writes signed [-10000..+10000] stick outputs to SHARED->aux_status[0..3] (0x10000368..0x1000036E)
 *     in stock order [L_X, L_Y, R_Y, R_X], preserving 100% of FreedomTX stick calibration & models.
 */
#ifndef MAMBO_GIMBAL_H
#define MAMBO_GIMBAL_H

#include <stdint.h>

typedef struct {
    uint8_t  init_ok;
    uint8_t  calib_loaded[2];
    uint32_t sample_count;
    uint32_t last_trigger_us[2];
    int16_t  raw_b[2][3];   /* Last scaled B=(bx,by,bz) for Left[0] and Right[1] */
    int16_t  stick_out[4];  /* Last computed [L_X, L_Y, R_X, R_Y] in [-10000..+10000] */
} MamboGimbalState;

extern MamboGimbalState g_gimbal;

void mambo_gimbal_pins_safe(void); /* Call BEFORE sx1281_begin() so PE8/PD7 CS stay HIGH */
void mambo_gimbal_init(void);
void mambo_gimbal_poll(void);

#endif /* MAMBO_GIMBAL_H */
