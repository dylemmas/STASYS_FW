# PlatformIO and VS Code Integration Design

**Last updated:** 2026-12-26

## Goal

Make the existing firmware directory a complete PlatformIO/VS Code project so the user can build, flash, and monitor the ESP32 firmware without changing the established ESP-IDF component layout.

## Current structure

- `platformio.ini` already selects `esp32dev`, Espressif32 6.12.0, ESP-IDF, release mode, 240 MHz CPU, and `partitions.csv`.
- `src/` contains the application entry point.
- `components/` contains ESP-IDF components for the application protocol, sensors, and system configuration.
- The root CMake file supports native ESP-IDF project tooling as a secondary path.

## Design

Retain the current source layout and make only integration-oriented changes:

1. Keep `platformio.ini` as the canonical PlatformIO build configuration.
2. Add VS Code workspace settings that identify PlatformIO as the project environment and avoid treating generated `.pio` output as source.
3. Add VS Code task definitions for build, clean, upload, and serial monitor, using PlatformIO CLI and Windows-compatible command invocation.
4. Add a launch configuration only where it provides useful PlatformIO serial-monitor integration; flashing remains an explicit task because it changes hardware state.
5. Validate the project with `pio run`. If compilation exposes source/configuration defects that prevent PlatformIO integration, make only targeted fixes required for a successful build.

## Workflows

- Build: `pio run`
- Clean: `pio run -t clean`
- Upload: `pio run -t upload`
- Monitor: `pio device monitor -b 115200`
- Combined upload and monitor: run upload, then monitor as separate tasks.

The setup will not flatten or duplicate the ESP-IDF components, add a second build system, or introduce a test framework that is not already present.

## Validation

Confirm that the PlatformIO project is recognized from the repository root and that `pio run` reaches compilation. Report any hardware-dependent validation (upload/monitor) separately when no board or COM port is connected.
