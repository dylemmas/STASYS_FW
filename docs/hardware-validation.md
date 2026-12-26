# Hardware validation — STASYS v2

**Last updated:** 2026-12-26

Record each test with board identity, firmware commit, tool versions, and raw evidence.

## Targets

| Item | Required evidence |
|------|-------------------|
| Shot detection | 10 m air; recall ≥ 95 %, false positives < 2 % per session |
| Event latency | Piezo scope edge vs BT timestamp < 20 ms typical |
| Aim correlation | 50-shot paper target; trend correlation only (no ring scoring claim) |
| BT stress | Reconnect, congestion; zero lost shot/analytics events per session |
| Calibration | Bench rotation per mount mode 0–6; 20 dry-fires stable metrics |
| IMU variant | BV-BRINGUP (MPU-6050 whoami 0x68) and BV-PROD (ICM-42688-P whoami 0x47) |

## Procedure log template

```
Date:
Board:                 (BV-BRINGUP | BV-PROD)
Firmware commit:
pio / esptool version:
IMU whoami:            (GET_INFO.mpu_whoami)
Mag present:           (sensor_health bit 0x08)
Calibration quality:   (EVT_CALIBRATION_DONE.quality)
Mount mode:
Results:
  - shots fired / detected:
  - analytics packets received:
  - reconnect passes:
Unexplained failures:
```

## Framed protocol smoke test

1. Connect SPP, complete the [v3 handshake](STASYS_AUTH_PROTOCOL.md) and wait for `OK\n`.
2. `CMD_GET_INFO (0x03)` → `RSP_INFO`; confirm feature bits `0x0040|0x0080|0x0100|0x0200|0x0400` as applicable.
3. Follow the [quick calibration workflow](STASYS_AUTH_PROTOCOL.md#7-android-sensor-calibration) on a stationary standalone device. Confirm ACK, detailed status and completion.
4. `CMD_START_SESSION (0x01)` → `EVT_SESSION_STARTED (0x10)`.
5. Fire; expect `EVT_SHOT_DETECTED (0x12)` and `EVT_SHOT_ANALYTICS (0x15)` for each shot.
6. `CMD_STOP_SESSION (0x02)` → `EVT_SESSION_STOPPED (0x11)` with correct `shot_count`.

## Regression checks

- Upload the current `esp32dev` image and open the serial monitor at 115200 baud. Verify one `SENS` line per second with or without an app connection. It includes acceleration, gyroscope, magnetometer, peak piezo and battery readings. A `0` in `valid[imu,mag,piezo,batt]` marks an unavailable reading. During quick calibration, the motion fields are marked unavailable while the calibration worker owns those sensors.
- Leave a fresh connection idle before proof. Confirm that the board requests disconnect after about 10 seconds and accepts a new connection.
- Confirm the Android and Python clients can reconnect, receive telemetry and request configuration.
- Run a second session without any events. Confirm a count of zero even if the first session had events.
- Complete the Android acceptance checklist in section 7.8 of the protocol guide. Verify the new stored quality, failure preservation and reconnect recovery on both supported IMUs.
- Confirm mode 2 suppresses both legacy packets while framed commands still work.

## Build and host checks

```text
pio run -e esp32dev
python -m unittest discover -s test -v
```

Before flashing, check the partition table that PlatformIO actually built.
The project requests `partitions.csv`, while the checked-in
`sdkconfig.esp32dev` selects `partitions_singleapp.csv`. Compare the generated
table against the target board's existing layout, especially the NVS and
application offsets. Save the build log and size report with the board test.
