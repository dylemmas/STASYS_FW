# STASYS firmware audit and operating guide

**Last updated:** 2026-12-26


> Follow-up: quick calibration and the Android status protocol were revised after this audit. See [Android calibration workflow](STASYS_AUTH_PROTOCOL.md#7-android-sensor-calibration). The original audit results below describe the earlier revision.

26 December 2026 · ESP32 Dev Module · ESP-IDF via PlatformIO

**Recommendation.** Maintain the ESP-IDF components as the single firmware implementation. Keep all three Bluetooth packet types while clients depend on them. Build and bench-test this branch before merging or flashing production devices.

The review started from [main at e74cf09](https://github.com/dylemmas/STASYS_FW/commit/e74cf090b8a1ace657484305d25d301efa735e33). It reuses the repository's [Arduino removal commit](https://github.com/dylemmas/STASYS_FW/commit/256b32deed8e9cc7e8817aa6782f80d436d4a22f) and keeps the newer v3 guide and tests from main. The later telemetry-v2 work on `feat/telemetry-v2-shot-timing` remains separate. This review preserves the feature set on main.

## What changed

| Measure | Original | After cleanup |
| --- | ---: | ---: |
| C/C++ source files and headers in `src/` and `components/` | 45 | 21 |
| Lines in those files, including comments and blank lines | 7,911 | 2,773 |
| Lines in `src/main.cpp` | 652 | 198 |
| Passing host tests in this review | 51 | 55 |

The 5,138-line reduction includes 5,035 lines of old files and 103 net lines from the active implementation. Most removed files were outside the build. These figures measure maintenance work. A target build is still needed to quantify flash and RAM usage.

### Removed or consolidated

- **Old Arduino implementation.** The original [application build list](https://github.com/dylemmas/STASYS_FW/blob/e74cf090b8a1ace657484305d25d301efa735e33/src/CMakeLists.txt) registered only `main.cpp`. Removed `maintest.cpp` and 12 old source/header pairs for battery, Bluetooth, config, coredump, LED, OTA, protocol, security, sensor, session, shot detection and storage. The old `src/shot_detector.h` also competed with the ESP-IDF header. The native detector remains. Removing these old files does not disable an active OTA, LED or logging service. The original application never started those Arduino services.
- **Duplicate settings.** Kept the [compiled system configuration](../components/system_config/system_config.h) and deleted its identical top-level copy. The sensor scale constants now live together. Authentication constants belong to [app_protocol.h](../components/app_protocol/include/app_protocol.h). The legacy stream retains its original float rounding.
- **Duplicated runtime state.** One Bluetooth module owns connection state and writes. A single battery percentage serves the stream and sessions. The selected data mode determines legacy output. Removed unused task handles, pass-through queue functions, a redundant IMU success flag, the empty session event hook and unused session state accessors.
- **Tests and guides.** The host tests now exercise the bundled Python codec against fixed byte sequences and check the published test vector. The Android sample requires a binary handler for both the remainder after `OK` and subsequent reads. The sample is documentation only. Neither companion app was changed.

## How the firmware works

1. **Boot.** [main.cpp](../src/main.cpp) opens non-volatile storage (NVS), initializes I²C and ADC inputs, restores calibration and sets up the detector, analytics and command queue. The [sensor driver](../components/sensors/sensor_hal.cpp) supports MPU-6050 and ICM-42688-P, plus QMC5883P with HMC5883L fallback.
2. **Connect.** [spp_link.cpp](../src/spp_link.cpp) advertises `STASYS-XXXX` and handles one Bluetooth Classic serial connection. The device sends `READY v=3` and a challenge. The client sends its proof and waits for `OK`. Sampling can run before connection. Streaming waits for authentication.
3. **Sample.** The sensor task targets one output every 10 ms. It tries ten IMU reads, applies saved offsets and mount settings, feeds the detector and updates the 250-sample analytics buffer. The output uses the acceleration sample with the largest change, the average gyro reading, the maximum piezo reading and the magnetometer reading with offsets applied. Actual cadence depends on the hardware.
4. **Maintain battery and calibration.** The battery task averages successful ADC readings from 16 attempts once per second and prints the latest sensor snapshot on the serial console at 115200 baud. The calibration worker runs on request. It collects samples and saves offsets in the existing `calib` namespace. The board pin assignments, calibration key names, sensor ranges, detector thresholds and task stack sizes are unchanged.
5. **Handle commands and sessions.** [stasys_cmd](../components/stasys_cmd/stasys_cmd.cpp) handles ten commands for device information, configuration, sessions, calibration, mount mode and magnetic offsets. The TX task drains the framed queue. The session summary counts events since that session started. Individual event numbers still follow the running device counter.

| Header | Length | Purpose |
| --- | ---: | --- |
| `AA BB` | 36 bytes | Continuous telemetry in legacy-enabled modes |
| `AA CC` | 31 bytes | Legacy event notification in those modes |
| `AA 55` | 7–71 bytes | Commands, replies, calibration results and session events including analytics |

Selecting `data_mode = 2` suppresses both legacy streams. Framed commands and session events remain available. See the [Android guide](STASYS_AUTH_PROTOCOL.md) and [Python guide](STASYS_AUTH_PROTOCOL_PYTHON.md).

## Intentional behavior changes

| Area | Previous behavior | Revised behavior |
| --- | --- | --- |
| Idle Bluetooth connection | A silent client could occupy the connection indefinitely. | The existing TX task also checks the 10-second deadline on its normal 10 ms cycle. A fresh connection starts with a reset frame decoder. |
| Proof format | Extra characters after a valid proof were ignored. | Send exactly 64 hex digits after the prefix. LF and CRLF remain supported. The third failed attempt still disconnects. |
| Session count | A second session could include events from earlier sessions. | A session that starts at five and ends at eight reports three. The 16-bit wire count is unchanged. |
| Session time | The microsecond clock wrapped after about 71.6 minutes. | Elapsed time uses the full clock before conversion to milliseconds. The existing 32-bit start timestamp remains on the wire. |
| Framed messages | The maximum buffer was one byte smaller than the maximum frame. | It holds all 64 payload bytes plus seven framing bytes. The encoder also rejects a missing nonempty payload. |
| Calibration | A second job could enter during settling. Large squared sums could overflow. Some failed saves changed the active settings. | The busy flag covers queueing and settling. Sums use 64 bits. Each write and commit must succeed before RAM settings change. A failed multi-key save still warrants a reboot and readback check. |

## Verification and release decision

**Repeatable tests in this branch.** Run the following from the repository root. The three [native checks](../test/native/firmware_checks.cpp) need g++ or clang++ with C++17 support. Python reports them as skipped if neither is installed.

```text
python -m unittest discover -s test -v
```

The 51 original tests passed before cleanup. The new native checks failed against the original session count, 90-minute duration and maximum frame size, then passed after the fixes. The final run passed all 55 tests with no skips. The native checks cover payload lengths 0–64, CRC rejection, a counter wrap and consecutive sessions.

**Additional desktop checks during the audit.** A temporary harness linked the firmware C++ sources with desktop Mbed TLS and simulated ESP-IDF hardware, task and Bluetooth calls. It exercised four IMU/magnetometer combinations, the handshake and silent timeout, reconnection, congestion, the ten commands, mode 2, calibration and simulated storage errors. AddressSanitizer and UndefinedBehaviorSanitizer were enabled. Leak detection was unavailable in the sandbox. A second comparison gave identical output for 1,000 synthetic inputs across three encodings (36-byte telemetry, 31-byte event and 21-byte framed analytics, 88,000 bytes per version). These temporary harnesses are separate from the 55 checked-in tests.

**Before deploying**

1. Run `pio run -e esp32dev` and inspect the generated partition table. [platformio.ini](../platformio.ini) requests [partitions.csv](../partitions.csv), while [sdkconfig.esp32dev](../sdkconfig.esp32dev) selects `partitions_singleapp.csv`. The cleanup preserves both files. Verify the actual image layout against the board before flashing.
2. Complete the [board checks](hardware-validation.md) with the intended clients. Confirm timing, reconnection under load, repeated sessions, calibration after power cycling and battery readings. PlatformIO, the Xtensa toolchain and physical hardware were unavailable during this audit. The Android sample also needs a client-side build.
3. Keep this build in development until production credentials and Bluetooth transport policy have been implemented and tested. The public development fixture and `ESP_SPP_SEC_NONE` remain in place for client compatibility. No factory credentials were created or altered.

The original implementation is recoverable from the baseline commit. This branch changes no partitions, device provisioning or installed firmware.
