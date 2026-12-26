#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "sensor_hal.h"
#include "spp_link.h"
#include "stasys_cmd.h"
#include "stasys_cal.h"
#include "stasys_analytics.h"

#ifndef STASYS_DEBUG_SENS
#define STASYS_DEBUG_SENS 0
#endif
#include <cmath>
#include <cstdlib>
#include <cstring>

static const char *TAG = "stasys";
static staysys_hal_t sensors;

struct sensor_snapshot {
    staysys_packet_payload_t payload;
    bool imu_valid;
    bool mag_valid;
    bool piezo_valid;
};

// Keep only the latest sample and format it outside the sensor task.
static QueueHandle_t sensor_monitor_queue;

static void sensor_task(void *)
{
    int16_t last_mpu[6] = {0};
    int16_t cal_mpu[6] = {0};
    int16_t last_mag[3] = {0};
    int16_t cal_mag[3] = {0};
    float previous[3] = {0};
#if STASYS_DEBUG_SENS
    const int64_t diagnostic_interval_us = 500000;
    int64_t next_log_deadline = 0;
#endif
    while (true) {
        // Allow the calibration worker to own sensor acquisition after settling.
        // The Bluetooth command/response task remains active.
        if (stasys_cal_user_in_progress()) {
            const sensor_snapshot snapshot = {};
            xQueueOverwrite(sensor_monitor_queue, &snapshot);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        int64_t deadline = esp_timer_get_time() + STASYS_PACKET_PERIOD_US;

        float peak[3] = {0};
        float max_jerk = -1.0f;
        int64_t gyro_sum[3] = {0};
        int successful_mpu_reads = 0;
        uint16_t max_piezo = 0;
        bool piezo_valid = false;
        for (int i = 0; i < STASYS_OVERSAMPLE_LOOPS; ++i) {
            if (staysys_mpu_read(&sensors, last_mpu) != ESP_OK) {
                esp_rom_delay_us(STASYS_SENSOR_DELAY_US);
                continue;
            }
            stasys_cal_apply_imu(last_mpu, cal_mpu);
            stasys_analytics_push_imu(cal_mpu, &cal_mpu[3]);
            ++successful_mpu_reads;
            int piezo = 0;
            if (staysys_piezo_read(&sensors, &piezo) == ESP_OK) piezo_valid = true;
            if (piezo > max_piezo) max_piezo = (uint16_t)piezo;
            staysys_detector_sample_t det_sample = {
                .timestamp_us = (uint32_t)esp_timer_get_time(),
                .accel_x = cal_mpu[0],
                .accel_y = cal_mpu[1],
                .accel_z = cal_mpu[2],
                .gyro_x = cal_mpu[3],
                .gyro_y = cal_mpu[4],
                .gyro_z = cal_mpu[5],
                .piezo = (uint16_t)piezo,
                .piezo_filtered = 0,
                .valid = true,
            };
            staysys_shot_event_t shot_event;
            if (staysys_shot_detector_process(&det_sample, &shot_event)) {
                if (staysys_mag_read(&sensors, last_mag) == ESP_OK) {
                    stasys_cal_apply_mag(last_mag, cal_mag);
                    shot_event.mag_x = cal_mag[0];
                    shot_event.mag_y = cal_mag[1];
                    shot_event.mag_z = cal_mag[2];
                }
                spp_link_send_shot(shot_event);
                stasys_cmd_send_shot_framed(&shot_event);
                stasys_pkt_shot_analytics_t analytics;
                if (stasys_analytics_build_for_shot(shot_event.timestamp_us, shot_event.shot_number,
                                                  &analytics)) {
                    stasys_cmd_send_shot_analytics(&analytics);
                }
            }
            float current[3];
            for (int axis = 0; axis < 3; ++axis) {
                current[axis] = cal_mpu[axis] / (float)STASYS_ACCEL_LSB_PER_G * STASYS_GRAVITY_MPS2;
                gyro_sum[axis] += cal_mpu[axis + 3];
            }
            float jerk = fabsf(current[0] - previous[0]) +
                         fabsf(current[1] - previous[1]) +
                         fabsf(current[2] - previous[2]);
            if (jerk > max_jerk) {
                max_jerk = jerk;
                memcpy(peak, current, sizeof(peak));
            }
            memcpy(previous, current, sizeof(previous));
            esp_rom_delay_us(STASYS_SENSOR_DELAY_US);
        }
        if (successful_mpu_reads == 0) {
            const sensor_snapshot snapshot = {};
            xQueueOverwrite(sensor_monitor_queue, &snapshot);
            continue;
        }
        const bool mag_valid = staysys_mag_read(&sensors, last_mag) == ESP_OK;
        if (mag_valid) {
            stasys_cal_apply_mag(last_mag, cal_mag);
        } else {
            memset(cal_mag, 0, sizeof(cal_mag));
        }
        // Retain the legacy float rounding for byte-compatible telemetry.
        constexpr float legacy_deg_to_rad = 0.0174533f;
        float gyro[3];
        for (int axis = 0; axis < 3; ++axis) {
            gyro[axis] = (gyro_sum[axis] / (float)successful_mpu_reads) /
                         STASYS_GYRO_LSB_PER_DPS * legacy_deg_to_rad;
        }
        staysys_packet_payload_t payload = {
            .ax = peak[0], .ay = peak[1], .az = peak[2],
            .gx = gyro[0], .gy = gyro[1], .gz = gyro[2],
            .mag_x = cal_mag[0], .mag_y = cal_mag[1], .mag_z = cal_mag[2],
            .piezo = max_piezo, .battery = stasys_cmd_battery_percent(),
        };
        const sensor_snapshot snapshot = {payload, true, mag_valid, piezo_valid};
        xQueueOverwrite(sensor_monitor_queue, &snapshot);
#if STASYS_DEBUG_SENS
        int64_t now = esp_timer_get_time();
        if (now >= next_log_deadline) {
            int piezo_min = 4095, piezo_max = 0, piezo_sum = 0;
            int piezo_nonzero = 0, piezo_errors = 0;
            const int piezo_burst_count = 200;
            int64_t piezo_burst_start = esp_timer_get_time();
            for (int i = 0; i < piezo_burst_count; ++i) {
                int sample = 0;
                if (staysys_piezo_read(&sensors, &sample) != ESP_OK) {
                    ++piezo_errors;
                    continue;
                }
                if (sample < piezo_min) piezo_min = sample;
                if (sample > piezo_max) piezo_max = sample;
                piezo_sum += sample;
                if (sample != 0) ++piezo_nonzero;
            }
            int64_t piezo_burst_duration = esp_timer_get_time() - piezo_burst_start;
            int piezo_valid_count = piezo_burst_count - piezo_errors;
            ESP_LOGI(TAG, "PIEZO n=%d min=%d max=%d mean=%d nonzero=%d errs=%d dt_us=%lld",
                     piezo_burst_count,
                     piezo_valid_count ? piezo_min : 0,
                     piezo_max,
                     piezo_valid_count ? piezo_sum / piezo_valid_count : 0,
                     piezo_nonzero,
                     piezo_errors,
                     (long long)piezo_burst_duration);
            next_log_deadline = now + diagnostic_interval_us;
        }
#endif
        if (!stasys_cal_user_in_progress()) spp_link_send_telemetry(payload);
        int64_t remaining = deadline - esp_timer_get_time();
        if (remaining > 0) esp_rom_delay_us((uint32_t)remaining);
    }
}

static void battery_task(void *)
{
    const TickType_t report_period = pdMS_TO_TICKS(1000);
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        int sum = 0;
        int successful = 0;
        for (int i = 0; i < 16; ++i) {
            int raw = 0;
            if (staysys_battery_read(&sensors, &raw) == ESP_OK) {
                sum += raw;
                ++successful;
            }
        }
        const bool battery_valid = successful > 0;
        const float battery_raw = battery_valid ? sum / (float)successful : 0.0f;
        const float voltage = battery_raw / 4095.0f * 3.3f * STASYS_VOLTAGE_DIVIDER_RATIO;
        if (battery_valid) {
            stasys_cmd_set_battery_percent((uint8_t)staysys_battery_percentage(voltage));
        }

        sensor_snapshot snapshot = {};
        xQueuePeek(sensor_monitor_queue, &snapshot, 0);
        const auto &payload = snapshot.payload;
        ESP_LOGI(TAG, "SENS accel[m/s2]=(%.3f,%.3f,%.3f) gyro[rad/s]=(%.3f,%.3f,%.3f) "
                      "mag[raw]=(%d,%d,%d) piezo[raw]=%u battery=%.1f ADC,%.2f V,%u%% "
                      "valid[imu,mag,piezo,batt]=%d,%d,%d,%d",
                 payload.ax, payload.ay, payload.az,
                 payload.gx, payload.gy, payload.gz,
                 payload.mag_x, payload.mag_y, payload.mag_z, (unsigned)payload.piezo,
                 battery_raw, voltage, (unsigned)stasys_cmd_battery_percent(),
                 snapshot.imu_valid, snapshot.mag_valid, snapshot.piezo_valid, battery_valid);
        vTaskDelayUntil(&last_wake, report_period);
    }
}

extern "C" void app_main(void)
{
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs);
    ESP_ERROR_CHECK(staysys_sensors_init(&sensors));
    stasys_cal_bind_hal(&sensors);
    stasys_cal_init();
    stasys_analytics_init();
    stasys_cal_set_mag_present(sensors.qmc_present || sensors.hmc_present);
    staysys_shot_detector_init();
    stasys_cmd_init();
    stasys_cmd_set_mpu_whoami(sensors.imu_whoami);
    sensor_monitor_queue = xQueueCreate(1, sizeof(sensor_snapshot));
    if (sensor_monitor_queue == nullptr) abort();
    spp_link_start();
    if (xTaskCreatePinnedToCore(sensor_task, "sensor", 6144, NULL, 1, NULL, 1) != pdPASS) abort();
    if (xTaskCreatePinnedToCore(battery_task, "battery", 3072, NULL, 1, NULL, 0) != pdPASS) abort();
    ESP_LOGI(TAG, "native ESP-IDF firmware started");
}
