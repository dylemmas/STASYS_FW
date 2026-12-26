#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define STAYSYS_SYNC_BYTE_0     0xAAu
#define STAYSYS_SYNC_BYTE_1     0x55u
#define STAYSYS_MAX_PAYLOAD_SIZE 64u
// Sync (2), type (1), payload length (2) and CRC (2).
#define STAYSYS_MAX_PACKET_SIZE  (7u + STAYSYS_MAX_PAYLOAD_SIZE)

#define STAYSYS_PKT_CMD_START_SESSION  0x01u
#define STAYSYS_PKT_CMD_STOP_SESSION   0x02u
#define STAYSYS_PKT_CMD_GET_INFO       0x03u
#define STAYSYS_PKT_CMD_GET_CONFIG     0x04u
#define STAYSYS_PKT_CMD_SET_CONFIG     0x05u
#define STAYSYS_PKT_CMD_CALIBRATE_START  0x23u
#define STAYSYS_PKT_CMD_CALIBRATE_STATUS 0x24u
#define STAYSYS_PKT_CMD_SET_MOUNT_MODE   0x25u
#define STAYSYS_PKT_CMD_GET_CALIBRATION  0x26u
#define STAYSYS_PKT_CMD_SET_MAG_OFFSET   0x27u
#define STAYSYS_PKT_CMD_CAL_DETAIL       0x28u

#define STAYSYS_PKT_EVT_SESSION_STARTED 0x10u
#define STAYSYS_PKT_EVT_SESSION_STOPPED 0x11u
#define STAYSYS_PKT_EVT_SHOT_DETECTED   0x12u
#define STAYSYS_PKT_EVT_CALIBRATION_DONE 0x14u
#define STAYSYS_PKT_EVT_SHOT_ANALYTICS    0x15u

#define STAYSYS_PKT_RSP_ERROR          0x80u
#define STAYSYS_PKT_RSP_INFO           0x81u
#define STAYSYS_PKT_RSP_CONFIG         0x82u
#define STAYSYS_PKT_RSP_ACK            0x83u
#define STAYSYS_PKT_RSP_CAL_STATUS     0x84u
#define STAYSYS_PKT_RSP_CALIBRATION    0x85u
#define STAYSYS_PKT_RSP_CAL_DETAIL      0x86u

#define STAYSYS_FEATURE_LEGACY_STREAM  0x0040u
#define STAYSYS_FEATURE_CALIBRATED       0x0080u
#define STAYSYS_FEATURE_SHOT_EVENTS    0x0100u
#define STAYSYS_FEATURE_SHOT_ANALYTICS 0x0200u
#define STAYSYS_FEATURE_CAL_DETAIL     0x0400u

#pragma pack(push, 1)

typedef struct {
    uint32_t session_id;
    uint32_t timestamp_us;
    uint8_t  battery_percent;
    uint8_t  sensor_health;
    uint32_t free_heap;
} stasys_pkt_session_started_t;

typedef struct {
    uint32_t session_id;
    uint32_t duration_ms;
    uint16_t shot_count;
    uint8_t  battery_end;
    uint8_t  sensor_health;
} stasys_pkt_session_stopped_t;

typedef struct {
    uint32_t timestamp_us;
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
} stasys_pkt_shot_detected_t;

typedef struct {
    uint32_t firmware_version;
    uint8_t  hardware_rev;
    uint32_t build_timestamp;
    uint16_t supported_features;
    uint8_t  mpu_whoami;
    uint8_t  reserved[2];
} stasys_pkt_info_t;

typedef struct {
    uint8_t  sample_rate_hz;
    uint16_t piezo_threshold;
    uint16_t accel_threshold;
    uint16_t debounce_ms;
    uint8_t  led_enabled;
    uint8_t  data_mode;
    uint16_t streaming_rate_hz;
    char     device_name[20];
    uint8_t  reserved[19];
} stasys_pkt_config_t;

typedef struct {
    uint8_t error_code;
    char    message[32];
} stasys_pkt_error_t;

typedef struct {
    uint8_t command_id;
    uint8_t status;
} stasys_pkt_ack_t;

typedef struct {
    uint8_t quality;
    uint8_t is_calibrated;
    uint8_t in_progress;
} stasys_pkt_cal_status_t;

typedef struct {
    uint8_t quality;
    uint8_t is_calibrated;
} stasys_pkt_cal_done_t;

typedef struct {
    uint8_t phase;
    uint8_t progress;
    uint8_t result;
    uint8_t saved_quality;
    uint8_t is_calibrated;
    uint32_t attempt_id;
    uint32_t request_id;
} stasys_pkt_cal_detail_t;

typedef struct {
    uint32_t timestamp_us;
    uint16_t shot_number;
    uint16_t gyro_rms_mrad_s;
    uint16_t peak_jerk_centi_mps3;
    int16_t  mean_accel_z_mg;
    uint8_t  window_samples;
    uint8_t  reserved;
} stasys_pkt_shot_analytics_t;

typedef struct {
    int16_t mag_offset_x;
    int16_t mag_offset_y;
    int16_t mag_offset_z;
} stasys_pkt_mag_offset_t;

#pragma pack(pop)

typedef struct {
    uint8_t  type;
    uint16_t payload_len;
    uint8_t  payload[STAYSYS_MAX_PAYLOAD_SIZE];
} stasys_decoded_packet_t;

typedef struct {
    uint8_t  data[STAYSYS_MAX_PACKET_SIZE];
    uint16_t length;
} stasys_tx_item_t;

#ifdef __cplusplus
extern "C" {
#endif

uint16_t stasys_crc16_ccitt(const uint8_t *data, uint16_t len);
uint16_t stasys_encode_packet(uint8_t type, const void *payload, uint16_t len, uint8_t *out_buffer);
void stasys_decoder_init(void);
bool stasys_decode_byte(uint8_t byte, stasys_decoded_packet_t *out_pkt);

#ifdef __cplusplus
}
#endif
