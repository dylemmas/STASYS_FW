#include "stasys_cal.h"

#include <algorithm>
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
// The command and sensor tasks may run on either core. Copy a coherent
// snapshot under a short critical section; never hold it during I/O.
static portMUX_TYPE s_cal_lock = portMUX_INITIALIZER_UNLOCKED;
static stasys_cal_status_t s_status;
static uint8_t run_quick_calibration(uint8_t &quality);

static void set_phase(uint8_t phase, uint8_t progress)
{
    portENTER_CRITICAL(&s_cal_lock);
    s_status.phase = phase;
    s_status.progress = progress;
    portEXIT_CRITICAL(&s_cal_lock);
}
static stasys_cal_done_cb_t s_done_cb;

static void cal_worker_task(void *)
{
    uint8_t kick;
    while (true) {
        if (xQueueReceive(s_cal_queue, &kick, portMAX_DELAY) != pdTRUE) continue;
        vTaskDelay(pdMS_TO_TICKS(500));
        uint8_t quality = 0;
        const uint8_t result = run_quick_calibration(quality);
        // Queue the legacy completion event before another request can start.
        if (s_done_cb != NULL) s_done_cb(result == STASYS_CAL_SUCCESS ? quality : 0);
        portENTER_CRITICAL(&s_cal_lock);
        s_status.result = result;
        if (result == STASYS_CAL_SUCCESS) s_status.progress = 100;
        s_status.phase = STASYS_CAL_IDLE;
        portEXIT_CRITICAL(&s_cal_lock);
    }
}

static void apply_mount_rotation(uint8_t mode, int16_t *ax, int16_t *ay, int16_t *az)
{
    int16_t bx = *ax, by = *ay, bz = *az;
    switch (mode) {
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

// One complete versioned value, avoiding partially updated multi-key records.
static const char *RECORD_KEY = "record_v1";
#pragma pack(push, 1)
struct CalRecord {
    stasys_cal_data_t data;
    uint8_t quality;
};
#pragma pack(pop)
static_assert(sizeof(CalRecord) == 24, "Unexpected calibration record layout");

static esp_err_t load_from_nvs(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    CalRecord record{};
    size_t len = sizeof(record);
    err = nvs_get_blob(h, RECORD_KEY, &record, &len);
    if (err == ESP_OK) {
        nvs_close(h);
        if (len != sizeof(record) || record.data.mount_mode > STASYS_CAL_MOUNT_MODE_MAX ||
            record.quality > 100) return ESP_ERR_INVALID_SIZE;
        s_cal = record.data;
        s_status.saved_quality = record.quality;
        return ESP_OK;
    }
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        nvs_close(h);
        return err;
    }
    // Read the legacy record as a migration fallback. Its quality is unknown.
    // Missing fields in older calibration records retain their zero defaults.
    const auto i16 = [h](const char *key) {
        int16_t value = 0;
        return nvs_get_i16(h, key, &value) == ESP_OK ? value : (int16_t)0;
    };
    const auto u8 = [h](const char *key) {
        uint8_t value = 0;
        return nvs_get_u8(h, key, &value) == ESP_OK ? value : (uint8_t)0;
    };
    s_cal.accel_bias_x = i16("ax");
    s_cal.accel_bias_y = i16("ay");
    s_cal.accel_bias_z = i16("az");
    s_cal.gyro_bias_x = i16("gx");
    s_cal.gyro_bias_y = i16("gy");
    s_cal.gyro_bias_z = i16("gz");
    s_cal.mag_offset_x = i16("mx");
    s_cal.mag_offset_y = i16("my");
    s_cal.mag_offset_z = i16("mz");
    s_cal.temp_coeff = i16("tc");
    const uint8_t mode = u8("mm");
    s_cal.mount_mode = mode <= STASYS_CAL_MOUNT_MODE_MAX ? mode : 0;
    s_cal.is_calibrated = u8("cal") != 0;
    s_cal.factory_calibrated = u8("fcal") != 0;
    nvs_close(h);
    return ESP_OK;
}

static bool save_record(const stasys_cal_data_t &next, uint8_t quality)
{
    CalRecord record{next, quality};
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool saved = nvs_set_blob(h, RECORD_KEY, &record, sizeof(record)) == ESP_OK &&
                       nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (saved) {
        portENTER_CRITICAL(&s_cal_lock);
        s_cal = next;
        s_status.saved_quality = quality;
        s_status.is_calibrated = next.is_calibrated || next.factory_calibrated;
        portEXIT_CRITICAL(&s_cal_lock);
    }
    return saved;
}

void stasys_cal_init(void)
{
    memset(&s_cal, 0, sizeof(s_cal));
    s_status = {};
    if (load_from_nvs() != ESP_OK) {
        ESP_LOGW(TAG, "no NVS calib namespace; using defaults");
    } else {
        ESP_LOGI(TAG, "loaded cal=%d mount=%u accel_bias=(%d,%d,%d)",
                 s_cal.is_calibrated, (unsigned)s_cal.mount_mode,
                 s_cal.accel_bias_x, s_cal.accel_bias_y, s_cal.accel_bias_z);
    }
    s_status.is_calibrated = s_cal.is_calibrated || s_cal.factory_calibrated;
    if (s_cal_queue != NULL) return;
    s_cal_queue = xQueueCreate(1, sizeof(uint8_t));
    if (s_cal_queue == NULL) {
        ESP_LOGE(TAG, "calibration queue create failed");
        return;
    }
    if (xTaskCreatePinnedToCore(cal_worker_task, "cal_worker", 4096, NULL, 1, NULL, 0) != pdPASS) {
        vQueueDelete(s_cal_queue);
        s_cal_queue = NULL;
        ESP_LOGE(TAG, "cal_worker task create failed");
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

void stasys_cal_get_status(stasys_cal_status_t *out)
{
    if (out == NULL) return;
    portENTER_CRITICAL(&s_cal_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_cal_lock);
}

void stasys_cal_get(stasys_cal_data_t *out)
{
    if (out == NULL) return;
    portENTER_CRITICAL(&s_cal_lock);
    *out = s_cal;
    portEXIT_CRITICAL(&s_cal_lock);
}

bool stasys_cal_user_in_progress(void)
{
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    return status.phase != STASYS_CAL_IDLE;
}

bool stasys_cal_user_start_async(void)
{
    if (s_hal == NULL || !s_hal->mpu_ready || s_cal_queue == NULL) return false;
    portENTER_CRITICAL(&s_cal_lock);
    if (s_status.phase != STASYS_CAL_IDLE) {
        portEXIT_CRITICAL(&s_cal_lock);
        return false;
    }
    const stasys_cal_status_t previous = s_status;
    s_status.phase = STASYS_CAL_SETTLING;
    s_status.progress = 0;
    s_status.result = STASYS_CAL_NO_RESULT;
    ++s_status.attempt_id;
    portEXIT_CRITICAL(&s_cal_lock);
    const uint8_t kick = 1;
    if (xQueueSend(s_cal_queue, &kick, 0) == pdTRUE) return true;
    portENTER_CRITICAL(&s_cal_lock);
    s_status = previous;
    portEXIT_CRITICAL(&s_cal_lock);
    return false;
}

bool stasys_cal_is_active(void)
{
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    return status.is_calibrated != 0;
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
    if (stasys_cal_user_in_progress()) return false;
    stasys_cal_data_t next;
    stasys_cal_get(&next);
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    next.mag_offset_x = x;
    next.mag_offset_y = y;
    next.mag_offset_z = z;
    return save_record(next, status.saved_quality);
}

void stasys_cal_apply_imu(const int16_t raw[6], int16_t out[6])
{
    if (raw == NULL || out == NULL) {
        return;
    }
    stasys_cal_data_t cal;
    stasys_cal_get(&cal);
    out[0] = raw[0] - cal.accel_bias_x;
    out[1] = raw[1] - cal.accel_bias_y;
    out[2] = raw[2] - cal.accel_bias_z;
    out[3] = raw[3] - cal.gyro_bias_x;
    out[4] = raw[4] - cal.gyro_bias_y;
    out[5] = raw[5] - cal.gyro_bias_z;

    apply_mount_rotation(cal.mount_mode, &out[0], &out[1], &out[2]);

    /* temp_coeff reserved for future temp-compensated gyro (needs temp sample). */
    (void)cal.temp_coeff;
}

void stasys_cal_apply_mag(const int16_t raw[3], int16_t out[3])
{
    if (raw == NULL || out == NULL) {
        return;
    }
    stasys_cal_data_t cal;
    stasys_cal_get(&cal);
    out[0] = (int16_t)(raw[0] - cal.mag_offset_x);
    out[1] = (int16_t)(raw[1] - cal.mag_offset_y);
    out[2] = (int16_t)(raw[2] - cal.mag_offset_z);
}

bool stasys_cal_set_mount_mode(uint8_t mode)
{
    if (mode > STASYS_CAL_MOUNT_MODE_MAX || stasys_cal_user_in_progress()) return false;
    stasys_cal_data_t next;
    stasys_cal_get(&next);
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    next.mount_mode = mode;
    return save_record(next, status.saved_quality);
}

// General stationary gyro calibration. These conservative starting limits
// require board validation. Acceleration is used only to check stillness;
// the gravity vector must never be written as an accelerometer offset.
static uint8_t run_quick_calibration(uint8_t &quality)
{
    constexpr int target = 300;
    constexpr int min_valid = 270;
    constexpr float gravity_min = 0.8f;
    constexpr float gravity_max = 1.2f;
    constexpr float gyro_max_dps = 5.0f;
    constexpr float accel_span_g = 0.08f;
    constexpr float gyro_span_dps = 2.0f;
    int32_t gyro_sum[3]{};
    int16_t low[6], high[6];
    std::fill_n(low, 6, INT16_MAX);
    std::fill_n(high, 6, INT16_MIN);
    int valid = 0;
    set_phase(STASYS_CAL_SAMPLING, 5);
    for (int i = 0; i < target; ++i) {
        int16_t raw[6];
        if (staysys_mpu_read(s_hal, raw) == ESP_OK) {
            float norm_sq = 0.0f;
            for (int axis = 0; axis < 3; ++axis) {
                const float a = raw[axis] / (float)STASYS_ACCEL_LSB_PER_G;
                norm_sq += a * a;
                if (fabsf(raw[axis + 3] / STASYS_GYRO_LSB_PER_DPS) > gyro_max_dps)
                    return STASYS_CAL_MOVEMENT;
                gyro_sum[axis] += raw[axis + 3];
            }
            if (norm_sq < gravity_min * gravity_min || norm_sq > gravity_max * gravity_max)
                return STASYS_CAL_MOVEMENT;
            for (int axis = 0; axis < 6; ++axis) {
                low[axis] = std::min(low[axis], raw[axis]);
                high[axis] = std::max(high[axis], raw[axis]);
            }
            ++valid;
        }
        set_phase(STASYS_CAL_SAMPLING, (uint8_t)(5 + 85 * (i + 1) / target));
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    set_phase(STASYS_CAL_VALIDATING, 95);
    if (valid < min_valid) return STASYS_CAL_SENSOR_READ;
    float worst = 0.0f;
    for (int axis = 0; axis < 6; ++axis) {
        const float span = (float)((int32_t)high[axis] - low[axis]);
        const float limit = axis < 3 ? accel_span_g * STASYS_ACCEL_LSB_PER_G
                                     : gyro_span_dps * STASYS_GYRO_LSB_PER_DPS;
        worst = std::max(worst, span / limit);
    }
    if (worst > 1.0f) return STASYS_CAL_MOVEMENT;
    quality = (uint8_t)(100.0f - 99.0f * worst); // accepted range 1–100
    stasys_cal_data_t next;
    stasys_cal_get(&next);
    next.gyro_bias_x = (int16_t)(gyro_sum[0] / valid);
    next.gyro_bias_y = (int16_t)(gyro_sum[1] / valid);
    next.gyro_bias_z = (int16_t)(gyro_sum[2] / valid);
    next.is_calibrated = true;
    set_phase(STASYS_CAL_SAVING, 98);
    if (!save_record(next, quality)) return STASYS_CAL_STORAGE;
    ESP_LOGI(TAG, "quick calibration ok quality=%u valid=%d", (unsigned)quality, valid);
    return STASYS_CAL_SUCCESS;
}
