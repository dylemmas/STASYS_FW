# Hardware validation — STASYS v2

Record each test with board identity, firmware commit, tool versions, and raw evidence.

## Targets

| Item | Required evidence |
|------|-------------------|
| Shot detection | 10 m air; recall ≥ 95 %, false positives < 2 % per session |
| Event latency | Piezo scope edge vs BT timestamp < 20 ms typical |
| Aim correlation | 50-shot paper target at known range (5–25 m); impact point vs paper within 2–3 cm typical after v2 timing |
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

1. Connect SPP → expect `READY v=3\n`.
2. `CMD_GET_INFO (0x03)` → `RSP_INFO`; confirm feature bits `0x0040|0x0080|0x0100|0x0200` as applicable.
3. `CMD_CALIBRATE_START (0x23)` → ACK, then `EVT_CALIBRATION_DONE (0x14)`.
4. `CMD_START_SESSION (0x01)` → `EVT_SESSION_STARTED (0x10)`.
5. `CMD_SET_CONFIG (0x05)` with `reserved[0]=1` (telemetry v2 only) or `2` (v1+v2); confirm `RSP_CONFIG`.
6. Fire; expect `EVT_SHOT_DETECTED (0x12)` with `break_timestamp_us` and `EVT_SHOT_ANALYTICS (0x15)` per shot.
7. On the legacy stream, `AA BC` frames carry `packet_seq` + `timestamp_us` when v2 is enabled.
8. `CMD_STOP_SESSION (0x02)` → `EVT_SESSION_STOPPED (0x11)` with correct `shot_count`.

## Release gate commands

```text
python scripts/validate_partitions.py partitions.csv --flash-size 4MB
python scripts/check_release.py platformio.ini sdkconfig.defaults --production
pio run
python -m unittest discover -s test -v
```
