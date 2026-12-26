#include "stasys_cmd.h"

#include <atomic>
#include <string.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "stasys_session.h"
#include "stasys_cal.h"
#include "system_config.h"

static const char *TAG = "stasys_cmd";

#define STAYSYS_FW_VERSION 0x00010002u
#define STAYSYS_BUILD_TIMESTAMP 0u

static QueueHandle_t s_tx_queue;
static uint8_t s_mpu_whoami = STASYS_MPU_WHOAMI;
static std::atomic<uint8_t> s_battery_percent{0};
static std::atomic<uint8_t> s_data_mode{0};

static bool enqueue_packet(uint8_t type, const void *payload, uint16_t len)
{
    if (s_tx_queue == NULL) return false;
    stasys_tx_item_t item;
    item.length = stasys_encode_packet(type, payload, len, item.data);
    if (item.length == 0) return false;
    return xQueueSend(s_tx_queue, &item, 0) == pdTRUE;
}

static void send_ack(uint8_t cmd_id, uint8_t status)
{
    stasys_pkt_ack_t ack = {.command_id = cmd_id, .status = status};
    enqueue_packet(STAYSYS_PKT_RSP_ACK, &ack, sizeof(ack));
}

static void send_error(uint8_t code, const char *msg)
{
    stasys_pkt_error_t err;
    err.error_code = code;
    memset(err.message, 0, sizeof(err.message));
    if (msg != NULL) {
        strncpy(err.message, msg, sizeof(err.message) - 1);
    }
    enqueue_packet(STAYSYS_PKT_RSP_ERROR, &err, sizeof(err));
}

static void send_info(void)
{
    stasys_pkt_info_t info;
    memset(&info, 0, sizeof(info));
    info.firmware_version = STAYSYS_FW_VERSION;
    info.hardware_rev = 1;
    info.build_timestamp = STAYSYS_BUILD_TIMESTAMP;
    info.supported_features =
        STAYSYS_FEATURE_LEGACY_STREAM | STAYSYS_FEATURE_SHOT_EVENTS | STAYSYS_FEATURE_SHOT_ANALYTICS |
        STAYSYS_FEATURE_CAL_DETAIL;
    if (stasys_cal_is_active()) {
        info.supported_features |= STAYSYS_FEATURE_CALIBRATED;
    }
    info.mpu_whoami = s_mpu_whoami;
    enqueue_packet(STAYSYS_PKT_RSP_INFO, &info, sizeof(info));
}

static void send_cal_status(void)
{
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    stasys_pkt_cal_status_t st{};
    st.is_calibrated = status.is_calibrated;
    st.in_progress = status.phase != STASYS_CAL_IDLE;
    // Legacy quality is zero when busy, unknown or the last attempt failed.
    if (!st.in_progress && (status.result == STASYS_CAL_NO_RESULT || status.result == STASYS_CAL_SUCCESS))
        st.quality = status.saved_quality;
    enqueue_packet(STAYSYS_PKT_RSP_CAL_STATUS, &st, sizeof(st));
}

static void send_cal_detail(uint32_t request_id)
{
    stasys_cal_status_t status;
    stasys_cal_get_status(&status);
    const stasys_pkt_cal_detail_t pkt = {
        status.phase, status.progress, status.result, status.saved_quality,
        status.is_calibrated, status.attempt_id, request_id
    };
    enqueue_packet(STAYSYS_PKT_RSP_CAL_DETAIL, &pkt, sizeof(pkt));
}

static bool allow_calibration_change(void)
{
    if (stasys_session_is_streaming()) {
        send_error(0x02, "Session active");
        return false;
    }
    if (stasys_cal_user_in_progress()) {
        send_error(0x0b, "Calibration busy");
        return false;
    }
    return true;
}

static void on_cal_done(uint8_t quality)
{
    stasys_pkt_cal_done_t done;
    done.quality = quality;
    done.is_calibrated = stasys_cal_is_active() ? 1 : 0;
    enqueue_packet(STAYSYS_PKT_EVT_CALIBRATION_DONE, &done, sizeof(done));
    ESP_LOGI(TAG, "calibration done quality=%u", (unsigned)quality);
}

static void send_config(void)
{
    staysys_shot_detector_config_t det;
    staysys_shot_detector_get_config(&det);
    stasys_pkt_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.sample_rate_hz = 1000000u / STASYS_PACKET_PERIOD_US;
    cfg.piezo_threshold = det.piezo_threshold;
    cfg.accel_threshold = det.accel_threshold;
    cfg.debounce_ms = det.debounce_ms;
    cfg.led_enabled = 0;
    cfg.data_mode = s_data_mode;
    cfg.streaming_rate_hz = cfg.sample_rate_hz;
    strncpy(cfg.device_name, "STASYS", sizeof(cfg.device_name) - 1);
    enqueue_packet(STAYSYS_PKT_RSP_CONFIG, &cfg, sizeof(cfg));
}

static void dispatch_packet(const stasys_decoded_packet_t *cmd)
{
    switch (cmd->type) {
    case STAYSYS_PKT_CMD_GET_INFO:
        send_info();
        break;
    case STAYSYS_PKT_CMD_GET_CONFIG:
        send_config();
        break;
    case STAYSYS_PKT_CMD_SET_CONFIG:
        if (cmd->payload_len < sizeof(stasys_pkt_config_t)) {
            send_error(0x01, "Invalid config");
            break;
        }
        {
            const stasys_pkt_config_t *cfg = (const stasys_pkt_config_t *)cmd->payload;
            staysys_shot_detector_config_t det;
            staysys_shot_detector_get_config(&det);
            det.piezo_threshold = cfg->piezo_threshold;
            det.accel_threshold = cfg->accel_threshold;
            det.debounce_ms = cfg->debounce_ms;
            staysys_shot_detector_set_config(&det);
            s_data_mode = cfg->data_mode;
            send_config();
            send_ack(STAYSYS_PKT_CMD_SET_CONFIG, 0);
        }
        break;
    case STAYSYS_PKT_CMD_START_SESSION: {
        if (stasys_cal_user_in_progress()) {
            send_error(0x0b, "Calibration busy");
            break;
        }
        uint32_t session_id = (uint32_t)(esp_timer_get_time() & 0x7fffffff);
        if (!stasys_session_start(session_id, s_battery_percent)) {
            send_error(0x02, "Session active");
            break;
        }
        stasys_pkt_session_started_t pkt;
        memset(&pkt, 0, sizeof(pkt));
        const stasys_session_summary_t *sum = stasys_session_summary();
        pkt.session_id = sum->session_id;
        pkt.timestamp_us = sum->start_time_us;
        pkt.battery_percent = sum->battery_start;
        pkt.sensor_health =
            ((s_mpu_whoami == STASYS_MPU_WHOAMI || s_mpu_whoami == STASYS_ICM_WHOAMI) ? 0 : 0x01u) |
            stasys_cal_health_flags();
        pkt.free_heap = esp_get_free_heap_size();
        enqueue_packet(STAYSYS_PKT_EVT_SESSION_STARTED, &pkt, sizeof(pkt));
        send_ack(STAYSYS_PKT_CMD_START_SESSION, 0);
        ESP_LOGI(TAG, "session %lu started", (unsigned long)pkt.session_id);
        break;
    }
    case STAYSYS_PKT_CMD_CALIBRATE_START:
        if (!allow_calibration_change()) break;
        if (!stasys_cal_user_start_async()) {
            send_error(0x0e, "Calibration unavailable");
            break;
        }
        send_ack(STAYSYS_PKT_CMD_CALIBRATE_START, 0);
        break;
    case STAYSYS_PKT_CMD_CALIBRATE_STATUS:
        send_cal_status();
        break;
    case STAYSYS_PKT_CMD_CAL_DETAIL: {
        if (cmd->payload_len != sizeof(uint32_t)) {
            send_error(0x01, "Invalid cal detail request");
            break;
        }
        uint32_t request_id;
        memcpy(&request_id, cmd->payload, sizeof(request_id));
        send_cal_detail(request_id);
        break;
    }
    case STAYSYS_PKT_CMD_SET_MOUNT_MODE:
        if (!allow_calibration_change()) break;
        if (cmd->payload_len < 1) {
            send_error(0x0a, "Invalid mount");
            break;
        }
        if (!stasys_cal_set_mount_mode(cmd->payload[0])) {
            send_error(0x0a, "Mount save failed");
            break;
        }
        send_ack(STAYSYS_PKT_CMD_SET_MOUNT_MODE, 0);
        break;
    case STAYSYS_PKT_CMD_SET_MAG_OFFSET:
        if (!allow_calibration_change()) break;
        if (cmd->payload_len < sizeof(stasys_pkt_mag_offset_t)) {
            send_error(0x0c, "Invalid mag offset");
            break;
        }
        {
            const stasys_pkt_mag_offset_t *off = (const stasys_pkt_mag_offset_t *)cmd->payload;
            if (!stasys_cal_set_mag_offset(off->mag_offset_x, off->mag_offset_y, off->mag_offset_z)) {
                send_error(0x0c, "Mag offset save failed");
                break;
            }
            send_ack(STAYSYS_PKT_CMD_SET_MAG_OFFSET, 0);
        }
        break;
    case STAYSYS_PKT_CMD_GET_CALIBRATION: {
        stasys_cal_data_t cal;
        stasys_cal_get(&cal);
        enqueue_packet(STAYSYS_PKT_RSP_CALIBRATION, &cal, sizeof(cal));
        break;
    }
    case STAYSYS_PKT_CMD_STOP_SESSION: {
        stasys_session_summary_t stopped;
        if (!stasys_session_stop(s_battery_percent, &stopped)) {
            send_error(0x03, "No session");
            break;
        }
        stasys_pkt_session_stopped_t pkt;
        pkt.session_id = stopped.session_id;
        pkt.duration_ms = stopped.duration_ms;
        pkt.shot_count = stopped.shot_count;
        pkt.battery_end = stopped.battery_end;
        pkt.sensor_health = 0;
        enqueue_packet(STAYSYS_PKT_EVT_SESSION_STOPPED, &pkt, sizeof(pkt));
        send_ack(STAYSYS_PKT_CMD_STOP_SESSION, 0);
        break;
    }
    default:
        send_error(0xff, "Unknown command");
        break;
    }
}

void stasys_cmd_init(void)
{
    if (s_tx_queue == NULL) {
        s_tx_queue = xQueueCreate(48, sizeof(stasys_tx_item_t));
    }
    stasys_decoder_init();
    stasys_session_init();
    stasys_cal_set_done_callback(on_cal_done);
}

void stasys_cmd_set_mpu_whoami(uint8_t whoami) { s_mpu_whoami = whoami; }
void stasys_cmd_set_battery_percent(uint8_t percent) { s_battery_percent = percent; }
uint8_t stasys_cmd_battery_percent(void) { return s_battery_percent.load(); }

bool stasys_cmd_legacy_stream_enabled(void)
{
    return s_data_mode.load() != 2;
}

void stasys_cmd_feed_rx(const uint8_t *data, size_t length)
{
    if (data == NULL || length == 0) return;
    for (size_t i = 0; i < length; i++) {
        stasys_decoded_packet_t pkt;
        if (stasys_decode_byte(data[i], &pkt)) {
            dispatch_packet(&pkt);
        }
    }
}

void stasys_cmd_tx_dequeue_and_write(uint32_t spp_handle,
                                     bool (*write_fn)(uint32_t, const uint8_t *, size_t))
{
    if (s_tx_queue == NULL || write_fn == NULL || spp_handle == 0) return;
    stasys_tx_item_t item;
    while (xQueueReceive(s_tx_queue, &item, 0) == pdTRUE) {
        if (!write_fn(spp_handle, item.data, item.length)) {
            xQueueSendToFront(s_tx_queue, &item, 0);
            break;
        }
    }
}

void stasys_cmd_send_shot_framed(const staysys_shot_event_t *event)
{
    if (event == NULL || !stasys_session_is_streaming()) return;
    stasys_pkt_shot_detected_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.timestamp_us = event->timestamp_us;
    pkt.shot_number = event->shot_number;
    pkt.piezo_peak = event->piezo_peak;
    pkt.accel_peak_x = event->accel_peak_x;
    pkt.accel_peak_y = event->accel_peak_y;
    pkt.accel_peak_z = event->accel_peak_z;
    pkt.gyro_peak_x = event->gyro_peak_x;
    pkt.gyro_peak_y = event->gyro_peak_y;
    pkt.gyro_peak_z = event->gyro_peak_z;
    pkt.mag_x = event->mag_x;
    pkt.mag_y = event->mag_y;
    pkt.mag_z = event->mag_z;
    pkt.recoil_axis = event->recoil_axis;
    pkt.recoil_sign = event->recoil_sign;
    enqueue_packet(STAYSYS_PKT_EVT_SHOT_DETECTED, &pkt, sizeof(pkt));
}

void stasys_cmd_send_shot_analytics(const stasys_pkt_shot_analytics_t *analytics)
{
    if (analytics == NULL || !stasys_session_is_streaming()) {
        return;
    }
    enqueue_packet(STAYSYS_PKT_EVT_SHOT_ANALYTICS, analytics, sizeof(stasys_pkt_shot_analytics_t));
}
