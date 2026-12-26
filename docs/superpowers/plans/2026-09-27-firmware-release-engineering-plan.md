# Firmware Release Engineering and Validation Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make firmware builds reproducible, flash-safe, physically defensible, and continuously validated against protocol and hardware assumptions.

**Architecture:** Establish one authoritative PlatformIO configuration, validate actual flash geometry and partitions at build time, separate development and production security settings, and add host tests, fuzzing, static checks, and hardware validation before deployment.

**Tech Stack:** PlatformIO, ESP-IDF configuration, Python tests and fuzzing, partition validation, secret scanning, CI artifacts.

## File map

- Modify `platformio.ini` for authoritative CPU, flash, partition, and production environments.
- Modify `sdkconfig.defaults` and generated environment configuration to remove contradictions and document security provisioning.
- Modify `partitions.csv` to match confirmed flash and OTA requirements.
- Modify `.gitignore` for generated CMake and firmware artifacts.
- Create `scripts/validate_partitions.py` for offsets, sizes, overlap, and flash bounds.
- Create `scripts/check_release.py` for insecure settings and credential patterns.
- Modify `test/test_stasys_packet.py` and add parser fuzz coverage.
- Create `docs/hardware-validation.md` for board, sensors, ADC, Bluetooth, and OTA results.

## Tasks

### Task 1: Establish hardware facts

- [ ] Record exact module flash capacity from board marking and `esptool` output.
- [ ] Confirm MPU and QMC parts/addresses, ADC GPIOs, divider ratio, and external pull-ups.
- [ ] Record whether frames are telemetry-only or can trigger control or safety actions.

### Task 2: Reconcile flash and partitions

- [ ] Make PlatformIO, sdkconfig, and partitions agree on confirmed flash size.
- [ ] If rollback is required, use two app slots that fit; otherwise remove misleading OTA metadata and document recovery.
- [ ] Add a script that parses partitions, rejects overlaps, and verifies the highest end offset fits flash.
- [ ] Run it against the current table and resolve the current 2 MB versus 3 MB contradiction.

### Task 3: Remove configuration drift

- [ ] Make CPU frequency authoritative in one layer and assert it in CI.
- [ ] Remove unused Wi-Fi, BLE, and other components from the Classic-Bluetooth production profile unless required.
- [ ] Separate development and production environments so insecure transport cannot be enabled accidentally.
- [ ] Document which generated sdkconfig files are reproducible.

### Task 4: Add release security gates

- [ ] Fail release checks if production configuration contains `ESP_SPP_SEC_NONE`, fallback secrets, disabled secure boot, or disabled flash encryption.
- [ ] Keep secure-boot and flash-encryption provisioning separate from ordinary development flashing.
- [ ] Scan source, binaries, maps, and command lines for credential literals.
- [ ] Ignore `build/`, `.pio/`, firmware binaries, maps, and local credentials.

### Task 5: Expand automated protocol validation

- [ ] Add malformed-frame, boundary-length, replay, forged-tag, NaN/infinity, huge-chunk, and fragmentation tests.
- [ ] Add property tests for parser resynchronization and bounded memory.
- [ ] Add a byte-stream parser fuzz target asserting no unbounded allocation or crash.
- [ ] Run all host tests in CI for protocol, Bluetooth, and serialization changes.

### Task 6: Build and hardware validation

- [ ] Install the pinned PlatformIO platform in CI and run clean release builds.
- [ ] Inspect partition binary, flash arguments, firmware size, and forbidden-symbol scans.
- [ ] Test pairing, invalid and valid proofs, reconnect, close-during-write, congestion, sensor disconnect, ADC calibration, and watchdog behavior.
- [ ] Test power loss during update and verify rollback or documented recovery.
- [ ] Store results with firmware commit, board identity, and tool versions.

## Acceptance criteria

- Clean CI builds use consistent flash size, partition map, CPU frequency, and production security profile.
- Release checks fail on insecure transport or embedded fallback credentials.
- Host tests and parser fuzzing pass without unbounded memory behavior.
- Hardware validation records pairing, authentication, reconnect, sensor failure, ADC, watchdog, and update recovery.
- Generated artifacts and secrets cannot enter version control accidentally.
