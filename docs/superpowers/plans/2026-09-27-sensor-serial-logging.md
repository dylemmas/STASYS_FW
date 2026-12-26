# Sensor Serial Logging Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Print authenticated accelerometer, gyroscope, and magnetometer X/Y/Z readings to the serial monitor every 500 ms without changing the Bluetooth protocol.

**Architecture:** Reuse the already sampled and converted values in `sensor_task` rather than adding another I2C reader. Add a diagnostic timer based on `esp_timer_get_time()` and emit an ESP-IDF `ESP_LOGI` line after each completed sensor cycle once 500 ms has elapsed. Logging remains gated by the existing `BT_AUTHENTICATED` event and does not affect packet serialization or transmission.

**Tech Stack:** C++17-style ESP-IDF application code, FreeRTOS, ESP-IDF logging and timer APIs, PlatformIO, existing Python packet tests.

---

## File Map

- Modify `src/main.cpp` in `sensor_task`: retain the calculated accelerometer peak, averaged gyroscope values, and magnetometer raw values, then log them at a 500 ms cadence.
- Modify `components/system_config.h` only if a named diagnostic interval constant is preferred; the recommended implementation keeps this diagnostic-only interval local to `src/main.cpp` to avoid changing shared wire-format configuration.
- Do not modify `components/sensors/sensor_hal.cpp`: the existing MPU and QMC I2C read functions already provide the required data.
- Do not modify `components/app_protocol/`: serial diagnostics must not alter the 36-byte Bluetooth packet.
- Use the existing `test/test_stasys_packet.py` and a PlatformIO build for regression verification. No repository-supported embedded unit-test framework currently exists.

## Task 1: Add a 500 ms diagnostic interval and logging to the authenticated sensor task

**Files:**
- Modify: `src/main.cpp:250-325`

- [ ] **Step 1: Add the diagnostic interval constant beside the existing task state.**

Add this local constant at the start of `sensor_task`, before the task loop:

```cpp
static constexpr int64_t SENSOR_LOG_PERIOD_US = 500000;
int64_t next_sensor_log_us = 0;
```

The timer is local to the task, so it is accessed by only one FreeRTOS task and needs no lock.

- [ ] **Step 2: Preserve the existing converted gyroscope values in named locals.**

Replace the inline gyro expressions in the payload initializer with named values immediately before the initializer:

```cpp
float gyro[3] = {
    (gyro_sum[0] / (float)successful_mpu_reads) / 65.5f * 0.0174533f,
    (gyro_sum[1] / (float)successful_mpu_reads) / 65.5f * 0.0174533f,
    (gyro_sum[2] / (float)successful_mpu_reads) / 65.5f * 0.0174533f,
};
```

Use those values in the payload without changing numerical behavior:

```cpp
.gx = gyro[0],
.gy = gyro[1],
.gz = gyro[2],
```

- [ ] **Step 3: Emit one diagnostic line no more often than every 500 ms.**

Immediately after the `staysys_packet_payload_t payload` initializer, add:

```cpp
int64_t now_us = esp_timer_get_time();
if (next_sensor_log_us == 0 || now_us >= next_sensor_log_us) {
    ESP_LOGI(TAG,
             "SENS accel[m/s2]=(%.3f,%.3f,%.3f) "
             "gyro[rad/s]=(%.3f,%.3f,%.3f) "
             "mag[raw]=(%d,%d,%d)",
             payload.ax, payload.ay, payload.az,
             payload.gx, payload.gy, payload.gz,
             payload.mag_x, payload.mag_y, payload.mag_z);
    next_sensor_log_us = now_us + SENSOR_LOG_PERIOD_US;
}
```

This logs the same values that enter the packet. The existing `have_mag` behavior remains intact, so an unavailable magnetometer prints zero raw values exactly as the packet does. The first line appears on the first successful authenticated sensor cycle, then subsequent lines are spaced approximately 500 ms apart.

- [ ] **Step 4: Confirm the modified task still sends the unchanged payload.**

Check that the packet serialization and `spp_write()` block remain after the new log and still use the same `payload` object. Do not add serial writes, alter `STASYS_PACKET_SIZE`, or move the authentication gate.

- [ ] **Step 5: Run the existing host-side protocol tests.**

Run:

```text
python -m pytest test/test_stasys_packet.py -q
```

Expected: all existing packet tests pass, proving the protocol test fixtures remain unchanged.

- [ ] **Step 6: Build the ESP-IDF firmware.**

Run from the repository root:

```text
C:\Users\Rakha\.platformio\penv\Scripts\platformio.exe run
```

Expected: `SUCCESS`, with no compilation errors in `src/main.cpp`. The generated configuration must continue to select 240 MHz.

- [ ] **Step 7: Flash and verify the serial output on the connected board.**

Run:

```text
C:\Users\Rakha\.platformio\penv\Scripts\platformio.exe run --target upload --upload-port COM3
C:\Users\Rakha\.platformio\penv\Scripts\platformio.exe device monitor --port COM3 --baud 115200
```

After the Bluetooth client authenticates, verify lines match this shape approximately every 500 ms:

```text
I (...) stasys: SENS accel[m/s2]=(0.123,-0.456,9.810) gyro[rad/s]=(0.001,0.002,-0.003) mag[raw]=(12,-34,56)
```

Verify that no `SENS` lines appear before authentication, and that the existing binary Bluetooth packets continue to reach the authenticated client.

- [ ] **Step 8: Check the change for accidental scope expansion.**

Run:

```text
grep -n -E 'SENS|SENSOR_LOG_PERIOD_US|\.gx =|\.gy =|\.gz =' src/main.cpp
```

Expected: the only functional change is the local diagnostic timer, named gyro values, and `ESP_LOGI` output in `sensor_task`. Sensor HAL, protocol serialization, and authentication code remain unchanged.

## Verification Summary

- Host packet tests pass.
- PlatformIO firmware build passes.
- Generated build configuration remains at 240 MHz.
- Serial output appears only after authentication and at roughly 500 ms intervals.
- Each output line contains accelerometer, gyroscope, and magnetometer X/Y/Z values.
- Bluetooth packet bytes and packet timing remain unchanged apart from normal logging overhead.
