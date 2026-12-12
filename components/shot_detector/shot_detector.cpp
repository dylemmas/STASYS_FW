#include "shot_detector.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    staysys_detector_sample_t ring[STAYSYS_SHOT_DETECTOR_RING_SIZE];
    uint8_t ring_head;
    uint32_t last_shot_time_us;
    uint16_t shot_count;
    uint16_t max_piezo;
    int16_t max_accel[3];
    int16_t max_gyro[3];
    bool in_window;
    uint8_t window_pass_count;
    uint32_t window_start_us;
    uint32_t window_start_seq;
    uint16_t shot_peaks[10];
    uint8_t shot_peak_count;
    float piezo_filter;
    int16_t prev_accel[3];
    staysys_shot_detector_config_t cfg;
} shot_detector_state_t;

static shot_detector_state_t s_state;

static const staysys_shot_detector_config_t s_defaults = {
    .piezo_threshold = 800,
    .accel_threshold = 300,
    .debounce_ms = 200,
    .adaptive_threshold_enabled = false,
};

static int16_t jerk_magnitude(int16_t ax, int16_t ay, int16_t az, const int16_t prev[3])
{
    int32_t jx = abs(ax - prev[0]);
    int32_t jy = abs(ay - prev[1]);
    int32_t jz = abs(az - prev[2]);
    if (jx > INT16_MAX) jx = INT16_MAX;
    if (jy > INT16_MAX) jy = INT16_MAX;
    if (jz > INT16_MAX) jz = INT16_MAX;
    int32_t sum = jx + jy + jz;
    if (sum > INT16_MAX) sum = INT16_MAX;
    return (int16_t)sum;
}

static void estimate_recoil(const int16_t peak[3], int8_t *axis, int8_t *sign)
{
    int32_t ax = abs(peak[0]);
    int32_t ay = abs(peak[1]);
    int32_t az = abs(peak[2]);
    if (ax >= ay && ax >= az) {
        *axis = 0;
        *sign = (peak[0] >= 0) ? 1 : -1;
    } else if (ay >= ax && ay >= az) {
        *axis = 1;
        *sign = (peak[1] >= 0) ? 1 : -1;
    } else {
        *axis = 2;
        *sign = (peak[2] >= 0) ? 1 : -1;
    }
}

static bool sample_passes_thresholds(const staysys_detector_sample_t *s, const int16_t prev[3],
                                     uint16_t piezo_thr, uint16_t jerk_thr)
{
    if (s == NULL || !s->valid) return false;
    bool piezo_ok = s->piezo_filtered >= piezo_thr;
    bool jerk_ok = jerk_magnitude(s->accel_x, s->accel_y, s->accel_z, prev) >= (int16_t)jerk_thr;
    return piezo_ok && jerk_ok;
}

static uint16_t effective_piezo_threshold(void)
{
    if (!s_state.cfg.adaptive_threshold_enabled || s_state.shot_peak_count < 5) {
        return s_state.cfg.piezo_threshold;
    }
    uint32_t sum = 0;
    for (uint8_t i = 0; i < s_state.shot_peak_count; ++i) sum += s_state.shot_peaks[i];
    float mean = (float)sum / (float)s_state.shot_peak_count;
    uint32_t sum_sq = 0;
    for (uint8_t i = 0; i < s_state.shot_peak_count; ++i) {
        int32_t d = (int32_t)s_state.shot_peaks[i] - (int32_t)(mean + 0.5f);
        sum_sq += (uint32_t)(d * d);
    }
    float variance = (float)sum_sq / (float)s_state.shot_peak_count;
    float stddev = sqrtf(variance);
    uint32_t adaptive = (uint32_t)(mean + 2.0f * stddev + 0.5f);
    return (uint16_t)(adaptive > UINT16_MAX ? UINT16_MAX : adaptive);
}

static void update_peak_vectors(const staysys_detector_sample_t *sample)
{
    float amag = sqrtf((float)sample->accel_x * sample->accel_x +
                       (float)sample->accel_y * sample->accel_y +
                       (float)sample->accel_z * sample->accel_z);
    float prev_amag = sqrtf((float)s_state.max_accel[0] * s_state.max_accel[0] +
                            (float)s_state.max_accel[1] * s_state.max_accel[1] +
                            (float)s_state.max_accel[2] * s_state.max_accel[2]);
    if (amag > prev_amag) {
        s_state.max_accel[0] = sample->accel_x;
        s_state.max_accel[1] = sample->accel_y;
        s_state.max_accel[2] = sample->accel_z;
    }
    float gmag = sqrtf((float)sample->gyro_x * sample->gyro_x +
                       (float)sample->gyro_y * sample->gyro_y +
                       (float)sample->gyro_z * sample->gyro_z);
    float prev_gmag = sqrtf((float)s_state.max_gyro[0] * s_state.max_gyro[0] +
                            (float)s_state.max_gyro[1] * s_state.max_gyro[1] +
                            (float)s_state.max_gyro[2] * s_state.max_gyro[2]);
    if (gmag > prev_gmag) {
        s_state.max_gyro[0] = sample->gyro_x;
        s_state.max_gyro[1] = sample->gyro_y;
        s_state.max_gyro[2] = sample->gyro_z;
    }
}

void staysys_shot_detector_init(void)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.cfg = s_defaults;
}

void staysys_shot_detector_set_config(const staysys_shot_detector_config_t *cfg)
{
    if (cfg != NULL) s_state.cfg = *cfg;
}

void staysys_shot_detector_get_config(staysys_shot_detector_config_t *out)
{
    if (out != NULL) *out = s_state.cfg;
}

uint16_t staysys_shot_detector_shot_count(void) { return s_state.shot_count; }

bool staysys_shot_detector_process(const staysys_detector_sample_t *sample,
                                   staysys_shot_event_t *event_out)
{
    if (sample == NULL || !sample->valid) return false;

    s_state.piezo_filter = s_state.piezo_filter * 0.9f + (float)sample->piezo * 0.1f;
    staysys_detector_sample_t stored = *sample;
    stored.piezo_filtered = (uint16_t)s_state.piezo_filter;

    int16_t prev_for_jerk[3] = {
        s_state.prev_accel[0], s_state.prev_accel[1], s_state.prev_accel[2],
    };

    uint8_t head = s_state.ring_head;
    s_state.ring[head] = stored;
    s_state.ring_head = (uint8_t)((head + 1) % STAYSYS_SHOT_DETECTOR_RING_SIZE);

    uint16_t piezo_thr = effective_piezo_threshold();
    uint16_t jerk_thr = s_state.cfg.accel_threshold;
    bool passes = sample_passes_thresholds(&stored, prev_for_jerk, piezo_thr, jerk_thr);

    s_state.prev_accel[0] = sample->accel_x;
    s_state.prev_accel[1] = sample->accel_y;
    s_state.prev_accel[2] = sample->accel_z;

    if (passes) {
        if (!s_state.in_window) {
            s_state.in_window = true;
            s_state.window_pass_count = 0;
            s_state.window_start_us = sample->timestamp_us;
            s_state.window_start_seq = sample->sample_seq;
            s_state.max_piezo = sample->piezo;
            s_state.max_accel[0] = sample->accel_x;
            s_state.max_accel[1] = sample->accel_y;
            s_state.max_accel[2] = sample->accel_z;
            s_state.max_gyro[0] = sample->gyro_x;
            s_state.max_gyro[1] = sample->gyro_y;
            s_state.max_gyro[2] = sample->gyro_z;
        }
        s_state.window_pass_count++;
        if (sample->piezo > s_state.max_piezo) s_state.max_piezo = sample->piezo;
        update_peak_vectors(sample);
    }

    if (!s_state.in_window) return false;

    uint32_t window_us = sample->timestamp_us - s_state.window_start_us;
    if (window_us < 5000 && s_state.window_pass_count < STAYSYS_SHOT_DETECTOR_WINDOW * 2) {
        return false;
    }

    uint8_t confirmed = 0;
    for (uint8_t i = 0; i < STAYSYS_SHOT_DETECTOR_WINDOW; ++i) {
        uint8_t idx = (uint8_t)((head + STAYSYS_SHOT_DETECTOR_RING_SIZE - i) %
                                STAYSYS_SHOT_DETECTOR_RING_SIZE);
        const staysys_detector_sample_t *rs = &s_state.ring[idx];
        int16_t prev_ring[3] = {0, 0, 0};
        uint8_t prev_idx = (uint8_t)((idx + STAYSYS_SHOT_DETECTOR_RING_SIZE - 1) %
                                     STAYSYS_SHOT_DETECTOR_RING_SIZE);
        prev_ring[0] = s_state.ring[prev_idx].accel_x;
        prev_ring[1] = s_state.ring[prev_idx].accel_y;
        prev_ring[2] = s_state.ring[prev_idx].accel_z;
        if (sample_passes_thresholds(rs, prev_ring, piezo_thr, jerk_thr)) confirmed++;
    }

    s_state.in_window = false;
    s_state.window_pass_count = 0;
    if (confirmed < 2) return false;

    uint32_t debounce_us = (uint32_t)s_state.cfg.debounce_ms * 1000u;
    if (sample->timestamp_us - s_state.last_shot_time_us < debounce_us) return false;

    s_state.last_shot_time_us = sample->timestamp_us;
    s_state.shot_count++;

    if (event_out != NULL) {
        memset(event_out, 0, sizeof(*event_out));
        event_out->timestamp_us = sample->timestamp_us;
        event_out->break_timestamp_us = s_state.window_start_us;
        event_out->break_sample_seq = s_state.window_start_seq;
        event_out->shot_number = s_state.shot_count;
        event_out->piezo_peak = s_state.max_piezo;
        event_out->accel_peak_x = s_state.max_accel[0];
        event_out->accel_peak_y = s_state.max_accel[1];
        event_out->accel_peak_z = s_state.max_accel[2];
        event_out->gyro_peak_x = s_state.max_gyro[0];
        event_out->gyro_peak_y = s_state.max_gyro[1];
        event_out->gyro_peak_z = s_state.max_gyro[2];
        estimate_recoil(s_state.max_accel, &event_out->recoil_axis, &event_out->recoil_sign);
    }

    uint8_t pk_idx = s_state.shot_peak_count % 10;
    s_state.shot_peaks[pk_idx] = s_state.max_piezo;
    if (s_state.shot_peak_count < 10) s_state.shot_peak_count++;

    return event_out != NULL;
}
