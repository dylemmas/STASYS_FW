#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "system_config.h"

#define STASYS_CAL_MOUNT_MODE_MAX  6u
#define STASYS_ACCEL_1G_LSB        8192

#define STASYS_HEALTH_CAL_NEEDED   0x02u
#define STASYS_HEALTH_MAG_ABSENT    0x08u

#pragma pack(push, 1)

typedef struct {
    int16_t accel_bias_x;
    int16_t accel_bias_y;
    int16_t accel_bias_z;
    int16_t gyro_bias_x;
    int16_t gyro_bias_y;
    int16_t gyro_bias_z;
    int16_t mag_offset_x;
    int16_t mag_offset_y;
    int16_t mag_offset_z;
    int16_t temp_coeff;
    uint8_t mount_mode;
    bool    is_calibrated;
    bool    factory_calibrated;
} stasys_cal_data_t;

#pragma pack(pop)

typedef bool (*stasys_cal_sample_fn_t)(void *ctx, int16_t raw_mpu[6]);
typedef void (*stasys_cal_done_cb_t)(uint8_t quality);

#ifdef __cplusplus
extern "C" {
#endif

void stasys_cal_init(void);
const stasys_cal_data_t *stasys_cal_get(void);

void stasys_cal_apply_imu(const int16_t raw[6], int16_t out[6]);
void stasys_cal_apply_mag(const int16_t raw[3], int16_t out[3]);

bool stasys_cal_set_mount_mode(uint8_t mode);
bool stasys_cal_set_mag_offset(int16_t x, int16_t y, int16_t z);
bool stasys_cal_save(const stasys_cal_data_t *data);

void stasys_cal_set_mag_present(bool present);

uint8_t stasys_cal_health_flags(void);
bool stasys_cal_is_active(void);

/** Static user calibration (~3 s). @return quality 0–100, 0 on failure. */
uint8_t stasys_cal_run_user(stasys_cal_sample_fn_t sample_fn, void *ctx);

void stasys_cal_bind_hal(staysys_hal_t *hal);
void stasys_cal_set_done_callback(stasys_cal_done_cb_t cb);

bool stasys_cal_user_start_async(void);
bool stasys_cal_user_in_progress(void);
uint8_t stasys_cal_last_quality(void);

#ifdef __cplusplus
}
#endif
