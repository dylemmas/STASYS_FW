#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "system_config.h"

#define STASYS_CAL_MOUNT_MODE_MAX  6u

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

// Quick calibration state, independent of the saved calibration validity.
typedef enum {
    STASYS_CAL_IDLE = 0,
    STASYS_CAL_SETTLING = 1,
    STASYS_CAL_SAMPLING = 2,
    STASYS_CAL_VALIDATING = 3,
    STASYS_CAL_SAVING = 4
} stasys_cal_phase_t;

typedef enum {
    STASYS_CAL_NO_RESULT = 0,
    STASYS_CAL_SUCCESS = 1,
    STASYS_CAL_MOVEMENT = 2,
    STASYS_CAL_SENSOR_READ = 3,
    STASYS_CAL_STORAGE = 4
} stasys_cal_result_t;

typedef struct {
    uint8_t phase;
    uint8_t progress;
    uint8_t result;
    uint8_t saved_quality; // 0 = unknown, 1–100 = last successful quick calibration
    uint8_t is_calibrated; // a saved calibration is active
    uint32_t attempt_id;  // RAM only, increments on acceptance
} stasys_cal_status_t;
typedef void (*stasys_cal_done_cb_t)(uint8_t quality);

#ifdef __cplusplus
extern "C" {
#endif

void stasys_cal_init(void);
void stasys_cal_get(stasys_cal_data_t *out);
void stasys_cal_get_status(stasys_cal_status_t *out);

void stasys_cal_apply_imu(const int16_t raw[6], int16_t out[6]);
void stasys_cal_apply_mag(const int16_t raw[3], int16_t out[3]);

bool stasys_cal_set_mount_mode(uint8_t mode);
bool stasys_cal_set_mag_offset(int16_t x, int16_t y, int16_t z);

void stasys_cal_set_mag_present(bool present);

uint8_t stasys_cal_health_flags(void);
bool stasys_cal_is_active(void);

void stasys_cal_bind_hal(staysys_hal_t *hal);
void stasys_cal_set_done_callback(stasys_cal_done_cb_t cb);

bool stasys_cal_user_start_async(void);
bool stasys_cal_user_in_progress(void);

#ifdef __cplusplus
}
#endif
