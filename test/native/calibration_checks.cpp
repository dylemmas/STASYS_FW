#include "calibration_mock.h"
#include "stasys_cal.h"
#include "stasys_cmd.h"
#include "stasys_session.h"
#include "sensor_hal.h"

static staysys_hal_t hal{};
static int sample_index;
enum Scenario { Stable, Tilted, GyroMotion, AccelMotion, NoReads, MostlyMissing, Noisy };
static Scenario scenario = Stable;

int64_t esp_timer_get_time(void) { return (int64_t)elapsed_ticks * 1000; }
uint16_t staysys_shot_detector_shot_count(void) { return 0; }
void staysys_shot_detector_get_config(staysys_shot_detector_config_t *out) { *out = {}; }
void staysys_shot_detector_set_config(const staysys_shot_detector_config_t *) {}

int staysys_mpu_read(staysys_hal_t *, int16_t raw[6])
{
    int i = sample_index++;
    if (scenario == NoReads || (scenario == MostlyMissing && i % 5 == 0)) return ESP_FAIL;
    const int16_t stationary[] = {0, 0, STASYS_ACCEL_LSB_PER_G, 10, -20, 30};
    memcpy(raw, stationary, sizeof(stationary));
    if (scenario == Tilted) {
        raw[0] = STASYS_ACCEL_LSB_PER_G;
        raw[2] = 0;
        raw[3] = 55;
    }
    if (scenario == GyroMotion && i == 100) raw[4] = 600;
    if (scenario == AccelMotion && i == 100) raw[2] = 0;
    if (scenario == Noisy) raw[3] = (i % 2 == 0 ? 150 : -150);
    return ESP_OK;
}

static std::vector<Bytes> replies;
static bool collect(uint32_t, const uint8_t *data, size_t len)
{
    replies.emplace_back(data, data + len);
    return true;
}
static void drain()
{
    stasys_cmd_tx_dequeue_and_write(1, collect);
}
static void command(uint8_t type, const void *payload = nullptr, uint16_t len = 0)
{
    uint8_t frame[STAYSYS_MAX_PACKET_SIZE];
    unsigned count = stasys_encode_packet(type, payload, len, frame);
    stasys_cmd_feed_rx(frame, count);
    drain();
}
static Bytes reply(uint8_t type, size_t payload_size)
{
    assert(!replies.empty());
    Bytes b = replies.back();
    replies.clear();
    assert(b.size() == payload_size + 7 && b[2] == type);
    assert(stasys_crc16_ccitt(b.data() + 2, (uint16_t)(b.size() - 4)) ==
           (uint16_t)(b[b.size() - 2] | b.back() << 8));
    return Bytes(b.begin() + 5, b.end() - 2);
}
static stasys_pkt_cal_detail_t detail(uint32_t token = 0x12345678u)
{
    command(STAYSYS_PKT_CMD_CAL_DETAIL, &token, sizeof(token));
    Bytes b = reply(STAYSYS_PKT_RSP_CAL_DETAIL, 13);
    stasys_pkt_cal_detail_t status;
    memcpy(&status, b.data(), sizeof(status));
    assert(status.request_id == token);
    return status;
}
static stasys_cal_data_t data()
{
    command(STAYSYS_PKT_CMD_GET_CALIBRATION);
    Bytes b = reply(STAYSYS_PKT_RSP_CALIBRATION, 23);
    stasys_cal_data_t cal;
    memcpy(&cal, b.data(), sizeof(cal));
    return cal;
}
static void error(uint8_t code)
{
    assert(reply(STAYSYS_PKT_RSP_ERROR, 33)[0] == code);
}
static void ack(uint8_t command_id)
{
    assert(reply(STAYSYS_PKT_RSP_ACK, 2) == Bytes({command_id, 0}));
}
static void start()
{
    command(STAYSYS_PKT_CMD_CALIBRATE_START);
    ack(STAYSYS_PKT_CMD_CALIBRATE_START);
    auto s = detail();
    assert(s.phase == STASYS_CAL_SETTLING && s.progress == 0 && s.result == 0);
}
static void execute(Scenario next, bool success)
{
    sample_index = 0;
    scenario = next;
    try { worker(nullptr); assert(false); } catch (const WorkerIdle &) {}
    drain();
    Bytes b = reply(STAYSYS_PKT_EVT_CALIBRATION_DONE, 2);
    assert((b[0] != 0) == success);
}

int main()
{
    // Pre-existing offsets and settings survive migration and quick calibration.
    legacy = {{"ax", 12}, {"ay", -34}, {"az", 56}, {"gx", 8},
              {"mx", 100}, {"my", 200}, {"mz", -300}, {"mm", 2}, {"fcal", 1}};
    hal.mpu_ready = true;
    stasys_cal_bind_hal(&hal);
    stasys_cal_init();
    stasys_cmd_init();
    auto old = data();
    auto s = detail();
    assert(s.is_calibrated == 1 && s.saved_quality == 0 && s.attempt_id == 0);
    command(STAYSYS_PKT_CMD_CALIBRATE_STATUS);
    assert(reply(STAYSYS_PKT_RSP_CAL_STATUS, 3) == Bytes({0, 1, 0}));
    command(STAYSYS_PKT_CMD_GET_INFO);
    auto info = reply(STAYSYS_PKT_RSP_INFO, 14);
    assert((info[10] & 0x04) != 0);
    command(STAYSYS_PKT_CMD_CAL_DETAIL);
    error(0x01);

    command(STAYSYS_PKT_CMD_START_SESSION);
    ack(STAYSYS_PKT_CMD_START_SESSION);
    command(STAYSYS_PKT_CMD_CALIBRATE_START);
    error(0x02);
    command(STAYSYS_PKT_CMD_STOP_SESSION);
    ack(STAYSYS_PKT_CMD_STOP_SESSION);

    hal.mpu_ready = false;
    command(STAYSYS_PKT_CMD_CALIBRATE_START);
    error(0x0e);
    assert(detail().attempt_id == 0);
    hal.mpu_ready = true;

    start();
    assert(detail().attempt_id == 1);
    command(STAYSYS_PKT_CMD_CALIBRATE_START);
    error(0x0b);
    command(STAYSYS_PKT_CMD_START_SESSION);
    error(0x0b);
    uint8_t mode = 3;
    command(STAYSYS_PKT_CMD_SET_MOUNT_MODE, &mode, 1);
    error(0x0b);
    stasys_pkt_mag_offset_t mag{1, 2, 3};
    command(STAYSYS_PKT_CMD_SET_MAG_OFFSET, &mag, sizeof(mag));
    error(0x0b);

    on_delay = +[](unsigned ticks) {
        auto s = detail(0x98765432u);
        if (ticks == 500) assert(s.phase == STASYS_CAL_SETTLING);
        else assert(s.phase == STASYS_CAL_SAMPLING && s.progress >= 5 && s.progress <= 90);
    };
    execute(Tilted, true);
    on_delay = nullptr;
    s = detail();
    assert(s.phase == STASYS_CAL_IDLE && s.progress == 100 && s.result == STASYS_CAL_SUCCESS);
    assert(s.saved_quality == 100 && s.is_calibrated == 1 && save_calls == 1);
    assert(elapsed_ticks == 3500);
    auto accepted = data();
    assert(accepted.gyro_bias_x == 55 && accepted.gyro_bias_y == -20 && accepted.gyro_bias_z == 30);
    assert(accepted.accel_bias_x == old.accel_bias_x && accepted.accel_bias_y == old.accel_bias_y &&
           accepted.accel_bias_z == old.accel_bias_z && accepted.factory_calibrated);
    assert(accepted.mag_offset_x == old.mag_offset_x && accepted.mount_mode == old.mount_mode);
    assert(accepted.is_calibrated);
    Bytes saved = stored;

    auto check_failure = [&](Scenario input, uint8_t reason, unsigned expected_writes) {
        start();
        unsigned before = save_calls;
        execute(input, false);
        auto result = detail();
        assert(result.phase == STASYS_CAL_IDLE && result.result == reason &&
               result.saved_quality == 100 && result.is_calibrated);
        auto current = data();
        assert(memcmp(&current, &accepted, sizeof(current)) == 0);
        assert(stored == saved && save_calls == before + expected_writes);
        command(STAYSYS_PKT_CMD_CALIBRATE_STATUS);
        assert(reply(STAYSYS_PKT_RSP_CAL_STATUS, 3) == Bytes({0, 1, 0}));
    };
    check_failure(GyroMotion, STASYS_CAL_MOVEMENT, 0);
    check_failure(AccelMotion, STASYS_CAL_MOVEMENT, 0);
    check_failure(Noisy, STASYS_CAL_MOVEMENT, 0);
    check_failure(NoReads, STASYS_CAL_SENSOR_READ, 0);
    check_failure(MostlyMissing, STASYS_CAL_SENSOR_READ, 0);
    fail_save = true;
    check_failure(Stable, STASYS_CAL_STORAGE, 1);
    fail_save = false;
    fail_commit = true;
    check_failure(Stable, STASYS_CAL_STORAGE, 1);
    fail_commit = false;

    // Simulated reboot: restore the complete successful record and measured quality.
    stasys_cal_init();
    auto restored = data();
    assert(memcmp(&restored, &accepted, sizeof(restored)) == 0);
    s = detail();
    assert(s.attempt_id == 0 && s.result == 0 && s.saved_quality == 100 && s.is_calibrated);
    int16_t raw[6] = {8192, 0, 0, 55, -20, 30}, corrected[6]{};
    stasys_cal_apply_imu(raw, corrected);
    assert(corrected[3] == 0 && corrected[4] == 0 && corrected[5] == 0);

    // Fresh device: a failed first attempt must never create a valid calibration.
    stored.clear();
    legacy.clear();
    stasys_cal_init();
    start();
    execute(NoReads, false);
    assert(detail().is_calibrated == 0 && stored.empty());
    start();
    execute(Stable, true);
    s = detail();
    assert(s.is_calibrated && s.saved_quality == 100 && s.result == STASYS_CAL_SUCCESS);
}
