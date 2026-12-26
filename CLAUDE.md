# CLAUDE.md

**Last updated:** 2026-12-26

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Documentation convention

When creating or editing a Markdown file, add or refresh its `**Last updated:** YYYY-MM-DD` line immediately below the title. Use the current date in Asia/Jakarta. Keep original design, revision and historical dates separate. Refresh only files actually changed.

## Project overview

STASYS is an ESP32 Classic Bluetooth firmware project. It uses ESP-IDF APIs through PlatformIO, targets the `esp32dev` board, and builds a release image with a custom partition table. The firmware acquires motion, magnetic, piezo, and battery data and periodically sends a compact binary sensor packet over Bluetooth SPP. The SPP service uses `ESP_SPP_SEC_NONE` and gates telemetry on the [v3 proof exchange](docs/STASYS_AUTH_PROTOCOL.md). Read the [cleanup report](docs/FIRMWARE_AUDIT.md) for the scope and remaining board checks.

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

Host-side protocol tests live in `test/` and run with `python -m unittest discover -s test` from the repository root. Native session and protocol checks use g++ or clang++ when available. The tests run on the desktop; do not assume ESP32 hardware-dependent sensor code will run there.

The project can also be opened as a native ESP-IDF project because the root `CMakeLists.txt` calls the ESP-IDF project CMake integration, but `platformio.ini` is the checked-in build configuration and pins the Espressif32 platform version (`6.12.0`).

## Architecture

- [src/main.cpp](src/main.cpp) initializes NVS, sensors, calibration, analytics, commands and the link. It owns the sensor and battery tasks.
- [src/spp_link.cpp](src/spp_link.cpp) owns SPP, pairing callbacks, the v3 handshake, link mutex, legacy writes and the framed TX task.
- [components/sensors/](components/sensors/) is the hardware abstraction layer. It uses ESP-IDF's newer I2C master API for the MPU and the magnetometers (QMC5883P at `0x2C` with HMC5883L fallback at `0x1E`), and ADC oneshot APIs for the piezo and battery channels. Sensor pin/address mappings, sampling cadence, oversampling, and battery conversion constants are in [components/system_config/system_config.h](components/system_config/system_config.h).
- [components/app_protocol/](components/app_protocol/) owns the device/application wire format. `app_protocol.h` defines the 36-byte packet layout plus the legacy 31-byte shot packet (`0xAA 0xCC`); `app_protocol.cpp` serializes little-endian values. Changes here must remain compatible with the client that consumes the SPP stream.
- [components/shot_detector/](components/shot_detector/) is the piezo + accel-jerk shot detector (ESP-IDF native, no Arduino). `sensor_task` feeds calibrated samples on every oversample loop; detection emits `staysys_shot_event_t` consumed by legacy stream and framed protocol.
- [components/stasys_proto/](components/stasys_proto/) is the framed protocol (`0xAA 0x55` sync, CRC-16/CCITT) used alongside the legacy stream. Commands `0x01–0x05` and `0x23–0x28` (calibration, mount mode, mag offset); events `0x10–0x15`, responses `0x80–0x86`.
- [components/stasys_cmd/](components/stasys_cmd/) dispatches framed commands, owns the TX queue drained by the `spp_tx` task, and emits session/shot/analytics/calibration events. `data_mode == 2` disables the legacy `0xBB`/`0xCC` streams.
- [components/stasys_cal/](components/stasys_cal/) holds IMU/mag calibration: NVS namespace `calib` with a versioned `record_v1` value and legacy-key migration, bias subtraction, mount modes 0–6, asynchronous stationary gyroscope calibration with validation before save, and calibration health/status. The normal sensor task pauses during quick calibration. See section 7 of the Android protocol guide for command and status formats.
- [components/stasys_analytics/](components/stasys_analytics/) keeps a 250-sample calibrated-IMU ring and computes per-shot gyro RMS, peak jerk, and mean accel Z (`EVT_SHOT_ANALYTICS 0x15`).
- [components/system_config/](components/system_config/) is the ESP-IDF component wrapper for the shared system configuration header. Its CMake registration makes the configuration available as a component dependency; the implementation file is intentionally minimal.
- The [application build list](src/CMakeLists.txt) names both application sources. Other dependencies are declared by each component's `CMakeLists.txt`.
- [sdkconfig.defaults](sdkconfig.defaults) enables ESP32 Classic Bluetooth, Bluedroid, SPP, BR/EDR-only controller mode, a 1 kHz FreeRTOS tick, and performance optimization. [partitions.csv](partitions.csv) defines NVS, OTA metadata, one OTA app slot, and SPIFFS; keep firmware size within the configured app partition.
- [platformio.ini](platformio.ini) selects the ESP32 Dev Module, ESP-IDF framework, 240 MHz CPU, release build, 115200 monitor speed, and the custom partitions file.
- The `legacy/`, `include/`, `lib/`, and `scripts/` directories have been removed from the tree; older Arduino sketches and the release-check helper scripts are no longer part of the repository.

## Runtime flow

The [firmware report](docs/FIRMWARE_AUDIT.md) maps the active tasks and protocols. Both IMU variants use address `0x68`. Their WHO_AM_I values are `0x68` for MPU-6050 and `0x47` for ICM-42688-P. The TX task enforces the handshake deadline even when no data arrives.

When changing the wire format, review both [src/spp_link.cpp](src/spp_link.cpp) and [src/main.cpp](src/main.cpp) alongside the relevant component and host tools.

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