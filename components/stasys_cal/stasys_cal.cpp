#include "stasys_cal.h"

#include <math.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sensor_hal.h"

static const char *TAG = "stasys_cal";
static const char *NVS_NS = "calib";

static stasys_cal_data_t s_cal;
static bool s_mag_present = true;
static staysys_hal_t *s_hal;
static QueueHandle_t s_cal_queue;
static volatile bool s_cal_busy;
static volatile uint8_t s_last_quality;
static stasys_cal_done_cb_t s_done_cb;

static bool hal_mpu_sample(void *ctx, int16_t raw[6])
{
    (void)ctx;
    if (s_hal == NULL || raw == NULL) {
        return false;
    }
    return staysys_mpu_read(s_hal, raw) == ESP_OK;
}

static void cal_worker_task(void *)
{
    uint8_t kick;
    while (true) {
        if (xQueueReceive(s_cal_queue, &kick, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
        s_cal_busy = true;
        uint8_t quality = stasys_cal_run_user(hal_mpu_sample, NULL);
        s_last_quality = quality;
        s_cal_busy = false;
        if (s_done_cb != NULL) {
            s_done_cb(quality);
        }
    }
}

static void apply_mount_rotation(int16_t *ax, int16_t *ay, int16_t *az)
{
    int16_t bx = *ax, by = *ay, bz = *az;
    switch (s_cal.mount_mode) {
    case 0:
        break;
    case 1:
        *ax = by;
        *ay = (int16_t)(-bx);
        *az = bz;
        break;
    case 2:
        *ax = (int16_t)(-bx);
        *ay = (int16_t)(-by);
        *az = bz;
        break;
    case 3:
        *ax = (int16_t)(-by);
        *ay = bx;
        *az = bz;
        break;
    case 4:
        *ax = by;
        *ay = (int16_t)(-bz);
        *az = bx;
        break;
    case 5:
        *ax = by;
        *ay = bz;
        *az = (int16_t)(-bx);
        break;
    case 6:
        *ax = bz;
        *ay = by;
        *az = (int16_t)(-bx);
        break;
    default:
        break;
    }
}

static esp_err_t load_from_nvs(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    int16_t v;
    if (nvs_get_i16(h, "ax", &v) == ESP_OK) {
        s_cal.accel_bias_x = v;
    }
    if (nvs_get_i16(h, "ay", &v) == ESP_OK) {
        s_cal.accel_bias_y = v;
    }
    if (nvs_get_i16(h, "az", &v) == ESP_OK) {
        s_cal.accel_bias_z = v;
    }
    if (nvs_get_i16(h, "gx", &v) == ESP_OK) {
        s_cal.gyro_bias_x = v;
    }
    if (nvs_get_i16(h, "gy", &v) == ESP_OK) {
        s_cal.gyro_bias_y = v;
    }
    if (nvs_get_i16(h, "gz", &v) == ESP_OK) {
        s_cal.gyro_bias_z = v;
    }
    if (nvs_get_i16(h, "mx", &v) == ESP_OK) {
        s_cal.mag_offset_x = v;
    }
    if (nvs_get_i16(h, "my", &v) == ESP_OK) {
        s_cal.mag_offset_y = v;
    }
    if (nvs_get_i16(h, "mz", &v) == ESP_OK) {
        s_cal.mag_offset_z = v;
    }
    if (nvs_get_i16(h, "tc", &v) == ESP_OK) {
        s_cal.temp_coeff = v;
    }
    uint8_t u8;
    if (nvs_get_u8(h, "mm", &u8) == ESP_OK && u8 <= STASYS_CAL_MOUNT_MODE_MAX) {
        s_cal.mount_mode = u8;
    }
    if (nvs_get_u8(h, "cal", &u8) == ESP_OK) {
        s_cal.is_calibrated = u8 != 0;
    }
    if (nvs_get_u8(h, "fcal", &u8) == ESP_OK) {
        s_cal.factory_calibrated = u8 != 0;
    }
    nvs_close(h);
    return ESP_OK;
}

bool stasys_cal_save(const stasys_cal_data_t *data)
{
    if (data == NULL) {
        return false;
    }
    s_cal = *data;
    if (s_cal.mount_mode > STASYS_CAL_MOUNT_MODE_MAX) {
        s_cal.mount_mode = 0;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    nvs_set_i16(h, "ax", s_cal.accel_bias_x);
    nvs_set_i16(h, "ay", s_cal.accel_bias_y);
    nvs_set_i16(h, "az", s_cal.accel_bias_z);
    nvs_set_i16(h, "gx", s_cal.gyro_bias_x);
    nvs_set_i16(h, "gy", s_cal.gyro_bias_y);
    nvs_set_i16(h, "gz", s_cal.gyro_bias_z);
    nvs_set_i16(h, "mx", s_cal.mag_offset_x);
    nvs_set_i16(h, "my", s_cal.mag_offset_y);
    nvs_set_i16(h, "mz", s_cal.mag_offset_z);
    nvs_set_i16(h, "tc", s_cal.temp_coeff);
    nvs_set_u8(h, "mm", s_cal.mount_mode);
    nvs_set_u8(h, "cal", s_cal.is_calibrated ? 1 : 0);
    nvs_set_u8(h, "fcal", s_cal.factory_calibrated ? 1 : 0);
    esp_err_t err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved cal mount=%u accel_bias=(%d,%d,%d)",
                 (unsigned)s_cal.mount_mode, s_cal.accel_bias_x, s_cal.accel_bias_y,
                 s_cal.accel_bias_z);
    }
    return err == ESP_OK;
}

void stasys_cal_init(void)
{
    memset(&s_cal, 0, sizeof(s_cal));
    if (load_from_nvs() != ESP_OK) {
        ESP_LOGW(TAG, "no NVS calib namespace; using defaults");
    } else {
        ESP_LOGI(TAG, "loaded cal=%d mount=%u accel_bias=(%d,%d,%d)",
                 s_cal.is_calibrated, (unsigned)s_cal.mount_mode,
                 s_cal.accel_bias_x, s_cal.accel_bias_y, s_cal.accel_bias_z);
    }
    if (s_cal_queue == NULL) {
        s_cal_queue = xQueueCreate(1, sizeof(uint8_t));
    }
    if (s_cal_queue != NULL) {
        static bool task_started;
        if (!task_started) {
            task_started = true;
            if (xTaskCreatePinnedToCore(cal_worker_task, "cal_worker", 4096, NULL, 1, NULL, 0) !=
                pdPASS) {
                ESP_LOGE(TAG, "cal_worker task create failed");
            }
        }
    }
}

void stasys_cal_bind_hal(staysys_hal_t *hal)
{
    s_hal = hal;
}

void stasys_cal_set_done_callback(stasys_cal_done_cb_t cb)
{
    s_done_cb = cb;
}

bool stasys_cal_user_in_progress(void)
{
    return s_cal_busy;
}

uint8_t stasys_cal_last_quality(void)
{
    return s_last_quality;
}

bool stasys_cal_user_start_async(void)
{
    if (s_hal == NULL || s_cal_queue == NULL) {
        return false;
    }
    if (s_cal_busy) {
        return false;
    }
    uint8_t kick = 1;
    return xQueueSend(s_cal_queue, &kick, 0) == pdTRUE;
}

const stasys_cal_data_t *stasys_cal_get(void)
{
    return &s_cal;
}

bool stasys_cal_is_active(void)
{
    return s_cal.is_calibrated || s_cal.factory_calibrated;
}

void stasys_cal_set_mag_present(bool present)
{
    s_mag_present = present;
}

uint8_t stasys_cal_health_flags(void)
{
    uint8_t flags = 0;
    if (!stasys_cal_is_active()) {
        flags |= STASYS_HEALTH_CAL_NEEDED;
    }
    if (!s_mag_present) {
        flags |= STASYS_HEALTH_MAG_ABSENT;
    }
    return flags;
}

bool stasys_cal_set_mag_offset(int16_t x, int16_t y, int16_t z)
{
    stasys_cal_data_t next = s_cal;
    next.mag_offset_x = x;
    next.mag_offset_y = y;
    next.mag_offset_z = z;
    return stasys_cal_save(&next);
}

void stasys_cal_apply_imu(const int16_t raw[6], int16_t out[6])
{
    if (raw == NULL || out == NULL) {
        return;
    }
    out[0] = raw[0] - s_cal.accel_bias_x;
    out[1] = raw[1] - s_cal.accel_bias_y;
    out[2] = raw[2] - s_cal.accel_bias_z;
    out[3] = raw[3] - s_cal.gyro_bias_x;
    out[4] = raw[4] - s_cal.gyro_bias_y;
    out[5] = raw[5] - s_cal.gyro_bias_z;

    apply_mount_rotation(&out[0], &out[1], &out[2]);

    /* temp_coeff reserved for future temp-compensated gyro (needs temp sample). */
    (void)s_cal.temp_coeff;
}

void stasys_cal_apply_mag(const int16_t raw[3], int16_t out[3])
{
    if (raw == NULL || out == NULL) {
        return;
    }
    out[0] = (int16_t)(raw[0] - s_cal.mag_offset_x);
    out[1] = (int16_t)(raw[1] - s_cal.mag_offset_y);
    out[2] = (int16_t)(raw[2] - s_cal.mag_offset_z);
}

bool stasys_cal_set_mount_mode(uint8_t mode)
{
    if (mode > STASYS_CAL_MOUNT_MODE_MAX) {
        return false;
    }
    s_cal.mount_mode = mode;
    return stasys_cal_save(&s_cal);
}

uint8_t stasys_cal_run_user(stasys_cal_sample_fn_t sample_fn, void *ctx)
{
    if (sample_fn == NULL) {
        return 0;
    }
    int32_t ax_sum = 0, ay_sum = 0, az_sum = 0;
    int32_t gx_sum = 0, gy_sum = 0, gz_sum = 0;
    int32_t ax_sq = 0, ay_sq = 0;
    int valid = 0;
    const int target = 300;

    for (int i = 0; i < target; i++) {
        int16_t raw[6];
        if (!sample_fn(ctx, raw)) {
            continue;
        }
        ax_sum += raw[0];
        ay_sum += raw[1];
        az_sum += raw[2] - STASYS_CAL_ACCEL_1G_LSB;
        gx_sum += raw[3];
        gy_sum += raw[4];
        gz_sum += raw[5];
        ax_sq += (int32_t)raw[0] * raw[0];
        ay_sq += (int32_t)raw[1] * raw[1];
        valid++;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (valid < 100) {
        ESP_LOGW(TAG, "user cal failed: %d samples", valid);
        return 0;
    }

    stasys_cal_data_t next = s_cal;
    next.accel_bias_x = (int16_t)(ax_sum / valid);
    next.accel_bias_y = (int16_t)(ay_sum / valid);
    next.accel_bias_z = (int16_t)(az_sum / valid);
    next.gyro_bias_x = (int16_t)(gx_sum / valid);
    next.gyro_bias_y = (int16_t)(gy_sum / valid);
    next.gyro_bias_z = (int16_t)(gz_sum / valid);
    next.is_calibrated = true;

    if (!stasys_cal_save(&next)) {
        return 0;
    }

    int32_t mean_x = ax_sum / valid;
    int32_t mean_y = ay_sum / valid;
    int32_t var_x = ax_sq / valid - mean_x * mean_x;
    int32_t var_y = ay_sq / valid - mean_y * mean_y;
    if (var_x < 0) {
        var_x = 0;
    }
    if (var_y < 0) {
        var_y = 0;
    }
    int variance = (int)sqrtf((float)(var_x + var_y));
    int quality = 100 - variance / 100;
    if (quality < 0) {
        quality = 0;
    }
    if (quality > 100) {
        quality = 100;
    }
    ESP_LOGI(TAG, "user cal ok quality=%d valid=%d", quality, valid);
    return (uint8_t)quality;
}
