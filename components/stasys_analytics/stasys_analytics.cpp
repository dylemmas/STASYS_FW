#include "stasys_analytics.h"

#include <math.h>
#include <string.h>

#define GYRO_LSB_PER_DPS 65.5f
#define DEG2RAD          0.0174532925f
#define ACCEL_LSB_PER_G  8192.0f

typedef struct {
    int16_t ax, ay, az;
    int16_t gx, gy, gz;
} analytics_slot_t;

static analytics_slot_t s_ring[STASYS_ANALYTICS_RING_SIZE];
static uint16_t s_head;
static uint16_t s_count;

static float gyro_rad_s(int16_t raw)
{
    return (raw / GYRO_LSB_PER_DPS) * DEG2RAD;
}

static float accel_mps2(int16_t raw)
{
    return (raw / ACCEL_LSB_PER_G) * 9.81f;
}

void stasys_analytics_init(void)
{
    memset(s_ring, 0, sizeof(s_ring));
    s_head = 0;
    s_count = 0;
}

void stasys_analytics_push_imu(const int16_t accel[3], const int16_t gyro[3])
{
    if (accel == NULL || gyro == NULL) {
        return;
    }
    analytics_slot_t *slot = &s_ring[s_head];
    slot->ax = accel[0];
    slot->ay = accel[1];
    slot->az = accel[2];
    slot->gx = gyro[0];
    slot->gy = gyro[1];
    slot->gz = gyro[2];
    s_head = (uint16_t)((s_head + 1u) % STASYS_ANALYTICS_RING_SIZE);
    if (s_count < STASYS_ANALYTICS_RING_SIZE) {
        s_count++;
    }
}

bool stasys_analytics_build_for_shot(uint32_t timestamp_us, uint16_t shot_number,
                                     stasys_pkt_shot_analytics_t *out)
{
    if (out == NULL || s_count == 0) {
        return false;
    }
    uint16_t n = s_count;
    if (n > STASYS_ANALYTICS_RING_SIZE) {
        n = STASYS_ANALYTICS_RING_SIZE;
    }

    double sum_sq = 0.0;
    float max_jerk = 0.0f;
    int32_t sum_az = 0;
    float prev_ax = 0.0f, prev_ay = 0.0f, prev_az = 0.0f;
    bool have_prev = false;

    uint16_t start = (uint16_t)((s_head + STASYS_ANALYTICS_RING_SIZE - n) % STASYS_ANALYTICS_RING_SIZE);
    for (uint16_t i = 0; i < n; i++) {
        const analytics_slot_t *s =
            &s_ring[(uint16_t)((start + i) % STASYS_ANALYTICS_RING_SIZE)];
        float gx = gyro_rad_s(s->gx);
        float gy = gyro_rad_s(s->gy);
        float gz = gyro_rad_s(s->gz);
        sum_sq += (double)(gx * gx + gy * gy + gz * gz);

        float ax = accel_mps2(s->ax);
        float ay = accel_mps2(s->ay);
        float az = accel_mps2(s->az);
        sum_az += s->az;

        if (have_prev) {
            float jerk = fabsf(ax - prev_ax) + fabsf(ay - prev_ay) + fabsf(az - prev_az);
            if (jerk > max_jerk) {
                max_jerk = jerk;
            }
        }
        prev_ax = ax;
        prev_ay = ay;
        prev_az = az;
        have_prev = true;
    }

    float rms = (float)sqrt(sum_sq / (double)n);
    float rms_scaled = rms * 1000.0f;
    if (!(rms_scaled >= 0.0f)) {
        rms_scaled = 0.0f;  /* guards NaN from corrupt samples */
    }
    if (rms_scaled > 65535.0f) {
        rms_scaled = 65535.0f;
    }
    uint16_t rms_mrad = (uint16_t)(rms_scaled + 0.5f);

    float jerk_scaled = max_jerk * 100.0f;
    if (!(jerk_scaled >= 0.0f)) {
        jerk_scaled = 0.0f;
    }
    if (jerk_scaled > 65535.0f) {
        jerk_scaled = 65535.0f;
    }
    uint16_t jerk_centi = (uint16_t)(jerk_scaled + 0.5f);

    int16_t mean_az_mg = (int16_t)((sum_az / (int32_t)n) * 1000 / (int32_t)ACCEL_LSB_PER_G);

    memset(out, 0, sizeof(*out));
    out->timestamp_us = timestamp_us;
    out->shot_number = shot_number;
    out->gyro_rms_mrad_s = rms_mrad;
    out->peak_jerk_centi_mps3 = jerk_centi;
    out->mean_accel_z_mg = mean_az_mg;
    out->window_samples = (uint8_t)(n > 255u ? 255u : n);
    return true;
}
