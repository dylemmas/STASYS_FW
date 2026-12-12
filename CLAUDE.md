# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project overview

STASYS is an ESP32 Classic Bluetooth firmware project. It uses ESP-IDF APIs through PlatformIO, targets the `esp32dev` board, and builds a release image with a custom partition table. The firmware acquires motion, magnetic, piezo, and battery data and periodically sends a compact binary sensor packet over Bluetooth SPP. Classic Bluetooth SPP stays unencrypted (`ESP_SPP_SEC_NONE`); application protocol v3 adds HMAC-SHA256 challenge-response before sensor frames. Spec: [docs/STASYS_AUTH_PROTOCOL.md](docs/STASYS_AUTH_PROTOCOL.md). Legacy greeting `READY v=2` still streams with no auth.

## Verified hardware notes

The connected GY-273 module is labeled HMC5883L but contains a QMC5883P-compatible sensor. It responds at I2C address `0x2C`, with chip ID `0x80` at register `0x00`; it does not respond at the HMC5883L address `0x1E`. QMC control register `0x0A` must be written with `0x55` to enable normal measurement mode at 50 Hz. Writing `0x0C` puts the sensor into suspend mode and produces zero magnetic readings. The firmware retains the HMC5883L probe as a compatibility fallback.

## Common commands

Run these from the repository root on Windows. PlatformIO Core must be installed and available as `pio` (or use the PlatformIO IDE integration).

```text
pio run                         # Build the ESP32 firmware
pio run -t clean                # Remove the PlatformIO build output
pio device list                 # List available serial ports
pio run -t upload               # Build and flash the connected board
pio device monitor -b 115200   # Open the firmware serial monitor
pio run -t upload && pio device monitor -b 115200
```

For a specific Windows COM port, add `--upload-port COMx` to the upload command and `--port COMx` to the monitor command. The configured monitor speed is 115200 baud.

Host-side protocol tests live in `test/` and run with `python -m unittest discover -s test` from the repository root (46 tests). They run on the desktop; do not assume ESP32 hardware-dependent sensor code will run there.

Host parsing guides: [docs/STASYS_PARSING_GUIDE_PYTHON.md](docs/STASYS_PARSING_GUIDE_PYTHON.md), [docs/STASYS_PARSING_GUIDE_ANDROID.md](docs/STASYS_PARSING_GUIDE_ANDROID.md) (auth in [docs/STASYS_AUTH_PROTOCOL.md](docs/STASYS_AUTH_PROTOCOL.md) / [docs/STASYS_AUTH_PROTOCOL_PYTHON.md](docs/STASYS_AUTH_PROTOCOL_PYTHON.md)).

The project can also be opened as a native ESP-IDF project because the root `CMakeLists.txt` calls the ESP-IDF project CMake integration, but `platformio.ini` is the checked-in build configuration and pins the Espressif32 platform version (`6.12.0`).

## Architecture

- [src/main.cpp](src/main.cpp) is the application coordinator and ESP-IDF entry point (`app_main`). It initializes NVS, creates the FreeRTOS event group, initializes sensors and Bluetooth, then starts the sensor and battery tasks. Bluetooth Classic SPP callbacks manage connection state and transmission; the link requires no BT pairing/encryption. Protocol v3 parses inbound `PROOF` lines for HMAC auth before streaming.
- [components/sensors/](components/sensors/) is the hardware abstraction layer. It uses ESP-IDF's newer I2C master API for the MPU and the magnetometers (QMC5883P at `0x2C` with HMC5883L fallback at `0x1E`), and ADC oneshot APIs for the piezo and battery channels. Sensor pin/address mappings, sampling cadence, oversampling, and battery conversion constants are in [components/system_config/system_config.h](components/system_config/system_config.h).
- [components/app_protocol/](components/app_protocol/) owns the device/application wire format. `app_protocol.h` defines the 36-byte packet layout plus the legacy 31-byte shot packet (`0xAA 0xCC`); `app_protocol.cpp` serializes little-endian values. Changes here must remain compatible with the client that consumes the SPP stream.
- [components/shot_detector/](components/shot_detector/) is the piezo + accel-jerk shot detector (ESP-IDF native, no Arduino). `sensor_task` feeds calibrated samples on every oversample loop; detection emits `staysys_shot_event_t` consumed by legacy stream and framed protocol.
- [components/stasys_proto/](components/stasys_proto/) is the framed protocol (`0xAA 0x55` sync, CRC-16/CCITT) used alongside the legacy stream. Commands `0x01–0x05` and `0x23–0x27` (calibration, mount mode, mag offset); events `0x10–0x15`, responses `0x80–0x85`.
- [components/stasys_cmd/](components/stasys_cmd/) dispatches framed commands, owns the TX queue drained by the `spp_tx` task, and emits session/shot/analytics/calibration events. `data_mode == 2` disables the legacy `0xBB`/`0xCC` streams.
- [components/stasys_cal/](components/stasys_cal/) holds IMU/mag calibration: NVS namespace `calib` (keys compatible with the legacy Arduino firmware), bias subtraction, mount modes 0–6, user calibration worker (300 samples, async), and calibration health flags.
- [components/stasys_analytics/](components/stasys_analytics/) keeps a 250-sample calibrated-IMU ring and computes per-shot gyro RMS, peak jerk, and mean accel Z (`EVT_SHOT_ANALYTICS 0x15`).
- [components/system_config/](components/system_config/) is the ESP-IDF component wrapper for the shared system configuration header. Its CMake registration makes the configuration available as a component dependency; the implementation file is intentionally minimal.
- Component dependencies are declared in each component's `CMakeLists.txt`: `src` requires `app_protocol`, `sensors`, `system_config`, and `bt`; and `sensors` requires `driver`, `esp_adc`, and `system_config`.
- [sdkconfig.defaults](sdkconfig.defaults) enables ESP32 Classic Bluetooth, Bluedroid, SPP, BR/EDR-only controller mode, a 1 kHz FreeRTOS tick, and performance optimization. [partitions.csv](partitions.csv) defines NVS, OTA metadata, one OTA app slot, and SPIFFS; keep firmware size within the configured app partition.
- [platformio.ini](platformio.ini) selects the ESP32 Dev Module, ESP-IDF framework, 240 MHz CPU, release build, 115200 monitor speed, and the custom partitions file.
- The `legacy/`, `include/`, `lib/`, and `scripts/` directories have been removed from the tree; older Arduino sketches and the release-check helper scripts are no longer part of the repository.

## Runtime flow

At startup, `app_main` initializes NVS and the sensor HAL, then starts Bluetooth SPP under the device name `STASYS-XXXX`. A connected client receives `READY v=3\n`, then `AUTH <nonce> <mac>\n`; after a valid `PROOF` line the firmware replies `OK\n` and only then streams. `READY v=2\n` from legacy firmware streams immediately (backward compatible). Telemetry is gated on both `BT_CONNECTED` and `BT_AUTHENTICATED` event bits. The framed protocol (`0xAA 0x55`: commands `0x01–0x05`, `0x23–0x27`; events `0x10–0x15`; responses `0x80–0x85`) runs on the same link; host helper in `tools/stasys_proto.py`. Set `data_mode = 2` to disable the legacy `0xBB`/`0xCC` streams. `sensor_task` oversamples the IMU/piezo inputs, applies `stasys_cal_apply_imu()` bias/mount correction, feeds the shot detector and the analytics ring, reads the magnetometer through `staysys_mag_read()` (QMC5883P preferred, HMC5883L fallback), and sends packets at `STASYS_PACKET_PERIOD_US`. Calibration (`stasys_cal`) and the `cal_worker` task are initialized in `app_main`; `staysys_sensors_init` auto-detects the IMU by WHO_AM_I and logs the I2C scan: MPU-6050 (whoami `0x68`) or ICM-42688-P (whoami `0x47`), both at I2C address `0x68`. `battery_task` periodically averages ADC samples and updates the battery percentage shared with the packet producer.

When changing protocol fields, sensor scaling, GPIOs, I2C addresses, task timing, or Bluetooth state handling, inspect both the relevant component and [src/main.cpp](src/main.cpp); these concerns cross component boundaries even though the code is split into ESP-IDF components.

## Behavioral guidelines to reduce common LLM coding mistakes.

Tradeoff: These guidelines bias toward caution over speed. For trivial tasks, use judgment.

1. Think Before Coding
Don't assume. Don't hide confusion. Surface tradeoffs.

Before implementing:

State your assumptions explicitly. If uncertain, ask.
If multiple interpretations exist, present them - don't pick silently.
If a simpler approach exists, say so. Push back when warranted.
If something is unclear, stop. Name what's confusing. Ask.
2. Simplicity First
Minimum code that solves the problem. Nothing speculative.

No features beyond what was asked.
No abstractions for single-use code.
No "flexibility" or "configurability" that wasn't requested.
No error handling for impossible scenarios.
If you write 200 lines and it could be 50, rewrite it.
Ask yourself: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

3. Surgical Changes
Touch only what you must. Clean up only your own mess.

When editing existing code:

Don't "improve" adjacent code, comments, or formatting.
Don't refactor things that aren't broken.
Match existing style, even if you'd do it differently.
If you notice unrelated dead code, mention it - don't delete it.
When your changes create orphans:

Remove imports/variables/functions that YOUR changes made unused.
Don't remove pre-existing dead code unless asked.
The test: Every changed line should trace directly to the user's request.

4. Goal-Driven Execution
Define success criteria. Loop until verified.

Transform tasks into verifiable goals:

"Add validation" → "Write tests for invalid inputs, then make them pass"
"Fix the bug" → "Write a test that reproduces it, then make it pass"
"Refactor X" → "Ensure tests pass before and after"
For multi-step tasks, state a brief plan:

1. [Step] → verify: [check]
2. [Step] → verify: [check]
3. [Step] → verify: [check]
Strong success criteria let you loop independently. Weak criteria ("make it work") require constant clarification.

These guidelines are working if: fewer unnecessary changes in diffs, fewer rewrites due to overcomplication, and clarifying questions come before implementation rather than after mistakes