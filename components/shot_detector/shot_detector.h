#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STAYSYS_SHOT_DETECTOR_RING_SIZE 10
#define STAYSYS_SHOT_DETECTOR_WINDOW    5

typedef struct {
    uint32_t timestamp_us;
    uint32_t sample_seq;
    int16_t  accel_x;
    int16_t  accel_y;
    int16_t  accel_z;
    int16_t  gyro_x;
    int16_t  gyro_y;
    int16_t  gyro_z;
    uint16_t piezo;
    uint16_t piezo_filtered;
    bool     valid;
} staysys_detector_sample_t;

typedef struct {
    uint16_t piezo_threshold;
    uint16_t accel_threshold;
    uint16_t debounce_ms;
    bool     adaptive_threshold_enabled;
} staysys_shot_detector_config_t;

typedef struct {
    uint32_t timestamp_us;
    uint32_t break_timestamp_us;
    uint32_t break_sample_seq;
    uint32_t packet_seq_at_confirm;
    uint16_t shot_number;
    uint16_t piezo_peak;
    int16_t  accel_peak_x;
    int16_t  accel_peak_y;
    int16_t  accel_peak_z;
    int16_t  gyro_peak_x;
    int16_t  gyro_peak_y;
    int16_t  gyro_peak_z;
    int16_t  mag_x;
    int16_t  mag_y;
    int16_t  mag_z;
    int8_t   recoil_axis;
    int8_t   recoil_sign;
} staysys_shot_event_t;

void staysys_shot_detector_init(void);
void staysys_shot_detector_set_config(const staysys_shot_detector_config_t *cfg);
void staysys_shot_detector_get_config(staysys_shot_detector_config_t *out);

/**
 * @return true when a new shot event is written to @p event_out.
 */
bool staysys_shot_detector_process(const staysys_detector_sample_t *sample,
                                   staysys_shot_event_t *event_out);

uint16_t staysys_shot_detector_shot_count(void);

#ifdef __cplusplus
}
#endif
