# Firmware Runtime Reliability Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make sensor initialization, sampling, conversion, and task scheduling recoverable, bounded, and numerically trustworthy.

**Architecture:** Treat initialization as a transaction with reverse-order cleanup and an explicit initialized state. Keep reads defensive and report validity rather than stale values. Use successful-sample accounting, calibrated ADC conversion, deadline-safe FreeRTOS pacing, and checked task creation.

**Tech Stack:** ESP-IDF I2C master, ADC oneshot and calibration APIs, FreeRTOS task timing, ESP-IDF error codes, Python unit tests for pure math.

## File map

- Modify `components/sensors/sensor_hal.h` for initialization/validity fields and cleanup declaration.
- Modify `components/sensors/sensor_hal.cpp` for cleanup, handle guards, identity checks, ADC calibration, and errors.
- Modify `components/system_config.h` for one authoritative hardware mapping and validated ranges.
- Modify `src/main.cpp` for read accounting, validity flags, deadline-safe scheduling, conversion, and task checks.
- Create `test/test_sensor_math.py` for battery, finite/range, and averaging tests.

## Tasks

### Task 1: Add failing pure math tests

- [ ] Test gyro averaging with all reads successful, one failed read, and zero successful reads.
- [ ] Test battery percentage at limits, midpoint, NaN, infinity, and invalid configuration.
- [ ] Test piezo conversion rejects negative and over-range ADC values.
- [ ] Run the focused tests and verify current behavior fails the new requirements.

### Task 2: Make initialization transactional

- [ ] Initialize all handles and validity flags to null or false before allocation.
- [ ] On every failure, delete resources in reverse order: ADC, QMC, MPU, then I2C bus.
- [ ] Return the original ESP error code and clear handles after cleanup.
- [ ] Add idempotent `staysys_sensors_deinit` for complete and partial states.
- [ ] Treat absent QMC as optional only after confirming its part and address; MPU and ADC failures remain fatal.
- [ ] Verify MPU identity and configuration before marking it ready.

### Task 3: Guard read APIs

- [ ] Require valid HAL, output pointers, initialized ADC, and initialized MPU/QMC handles before driver calls.
- [ ] Return `ESP_ERR_INVALID_ARG` for null arguments and `ESP_ERR_INVALID_STATE` for partial initialization.
- [ ] Clear QMC validity and output data after failed reads so stale values cannot be published.
- [ ] Add null, absent-device, failed-read, and partial-init tests.

### Task 4: Centralize ADC mapping and calibration

- [ ] Replace independent GPIO macros and hardcoded ADC channels with one board mapping.
- [ ] Add compile-time or startup validation so changed GPIOs cannot silently select wrong channels.
- [ ] Initialize ADC calibration for the selected attenuation and use `adc_cali_raw_to_voltage`.
- [ ] Define and test fallback behavior when eFuse calibration is unavailable.

### Task 5: Correct sampling and timing

- [ ] Divide gyro sums by successful reads, using `int64_t` accumulators and bounded oversampling.
- [ ] Reset jerk baseline and validity flags at each authenticated session.
- [ ] Clamp piezo values before converting to `uint16_t`.
- [ ] Use `vTaskDelayUntil` or an equivalent absolute schedule and define overrun behavior.
- [ ] Track watchdog and timing-overrun counters.

### Task 6: Make startup failures explicit

- [ ] Check both `xTaskCreatePinnedToCore` return values and task handles.
- [ ] Replace uncontrolled aborts for recoverable sensor absence with logged degraded mode.
- [ ] Add startup tests for event-group, sensor, Bluetooth, and task-creation failures.

## Acceptance criteria

- Every resource is released on every failed initialization path.
- No API dereferences a partial handle.
- Failed reads cannot become current data.
- Partial MPU failures do not bias gyro averages.
- ADC voltage uses calibration when available and never creates undefined percentages.
- Sampling remains scheduler-friendly after overruns.
