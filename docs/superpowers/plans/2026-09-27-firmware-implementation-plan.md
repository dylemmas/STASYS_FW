# STASYS Firmware Improvement Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans (recommended) to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Harden STASYS from bypassable Bluetooth telemetry into a testable production firmware with secure sessions, authenticated frames, reliable sensor behavior, and reproducible release validation.

**Architecture:** Implement gated phases. First define and test the wire contract and crypto primitives. Then replace Bluetooth authentication with a nonce-bound state machine and single-owner transmit path. Next repair sensor lifecycle and sampling correctness. Finally reconcile build settings and enforce release and hardware validation gates. Keep Classic Bluetooth SPP for compatibility, but require authenticated encrypted pairing.

**Tech Stack:** ESP-IDF, PlatformIO, Classic Bluetooth SPP, FreeRTOS, mbedTLS HMAC-SHA-256, ESP32 ADC calibration, Python unittest and parser fuzzing.

---

## File map

- `src/main.cpp`: Bluetooth lifecycle, authentication, transmit queue, sensor task, startup checks.
- `components/app_protocol/include/app_protocol.h`: versioned authentication and frame interfaces.
- `components/app_protocol/app_protocol.cpp`: HMAC, constant-time comparison, frame serialization, crypto cleanup.
- `components/sensors/sensor_hal.h` and `sensor_hal.cpp`: transactional initialization, cleanup, validation, ADC calibration.
- `components/system_config.h`: authoritative board mapping and validated constants.
- `tools/stasys_packet.py`: host handshake and authenticated bounded parser.
- `test/test_stasys_packet.py`, `test/test_auth_protocol.py`, `test/test_sensor_math.py`: host regression and negative tests.
- `platformio.ini`, `sdkconfig.defaults`, `sdkconfig.esp32dev`, `partitions.csv`: consistent build configuration.
- `.gitignore`, `scripts/validate_partitions.py`, `scripts/check_release.py`: release gates.
- `docs/hardware-validation.md`: target-board validation record.

## Phase 0: Baseline and decisions

### Task 0.1: Capture hardware and product assumptions

- [ ] Record exact ESP32 flash capacity using board markings and `esptool`.
- [ ] Confirm MPU and QMC parts and addresses, ADC GPIOs, divider ratio, and external I2C pull-ups.
- [ ] Confirm whether frames are telemetry-only or can trigger safety, control, or privileged actions.
- [ ] Record the baseline command and output:

```text
python -m unittest discover -s test -v
```

Expected baseline: existing tests pass, including tests that permit NaN and the legacy authentication scheme.

### Task 0.2: Freeze boundaries

- [ ] Keep changes within the files listed above.
- [ ] Do not flash hardware until protocol and partition decisions pass host and build validation.
- [ ] Separate development and production Bluetooth settings; never use a production fallback key.

**Gate:** Hardware facts and telemetry impact are recorded before final partition sizing or severity decisions.

## Phase 1: Secure protocol

### Task 1.1: Define exact wire bytes

- [ ] Define authentication messages and maximum sizes in C++ and Python: `READY v=2\n`, `AUTH <base64url nonce>\n`, and `PROOF <hex HMAC>\n`.
- [ ] Define HMAC input as `STASYS-AUTH/v2\0` plus device identity, connection generation, and raw nonce bytes.
- [ ] Define frames with magic, version, type, little-endian payload length, 64-bit counter, payload, and authentication tag.
- [ ] Reject unknown versions, oversized lengths, malformed proofs, duplicate counters, and non-finite values.
- [ ] Add failing tests for exact transcripts, boundary lengths, malformed headers, and replayed counters.

### Task 1.2: Implement cryptographic primitives

- [ ] Remove `STASYS_SECRET_KEY` from the public header.
- [ ] Add a production interface for a unique per-device key from protected provisioning storage.
- [ ] Implement:

```cpp
int staysys_auth_proof(const uint8_t *key, size_t key_len,
                       const uint8_t *transcript, size_t transcript_len,
                       uint8_t output[32]);
```

- [ ] Use mbedTLS HMAC-SHA-256, check every return code, zeroize temporary material, and clean contexts exactly once.
- [ ] Add known-vector, wrong-key, changed-nonce, changed-identity, changed-generation, and truncated-proof tests.

**Verification:** Focused authentication tests pass before changing Bluetooth callbacks.

## Phase 2: Bluetooth security and frames

### Task 2.1: Implement connection states

- [ ] Add `DISCONNECTED`, `WAITING_FOR_PROOF`, and `AUTHENTICATED` states.
- [ ] On every open, clear prior state, reset the parser, increment a generation, reject a second active connection, and generate a fresh random nonce.
- [ ] Add an authentication deadline, attempt limit, disconnect-on-failure, and session binding.
- [ ] Authenticate only after a correctly sized proof matches in constant time.
- [ ] Preserve bytes after the authentication line so a coalesced first frame is not lost.
- [ ] Test fragmentation, coalescing, wrong proofs, expiry, replay, reconnect, and exact maximum lengths.

### Task 2.2: Secure and serialize transport

- [ ] Replace `ESP_SPP_SEC_NONE` with authenticated and encrypted SSP pairing.
- [ ] Document passkey, bonding, and factory-enrollment policy.
- [ ] Disable general discoverability after provisioning.
- [ ] Funnel writes through one FreeRTOS TX task and queue; remove Bluetooth calls from critical sections.
- [ ] Check every write result and invalidate the generation on failure.
- [ ] Test close-during-write, congestion, queue-full, reconnect, and second-open behavior.

### Task 2.3: Authenticate telemetry frames

- [ ] Add a monotonic per-session counter.
- [ ] Authenticate complete headers and payloads using AEAD, or a domain-separated MAC when confidentiality is unnecessary.
- [ ] Reject duplicate and out-of-window counters.
- [ ] Update Python parsing to authenticate before decoding and cap input before buffer extension.
- [ ] Test forged bytes, recomputed XOR, truncation, replay, reordering, NaN, infinity, and oversized chunks.

**Gate:** No arbitrary line, replayed proof, forged frame, or duplicate counter produces authenticated telemetry.

## Phase 3: Sensor reliability

### Task 3.1: Add failing pure tests

- [ ] Test gyro averaging with all reads successful, one failed read, and zero successful reads.
- [ ] Test battery percentage at limits, midpoint, NaN, infinity, and invalid configuration.
- [ ] Test piezo conversion rejects negative and over-range ADC values.
- [ ] Confirm these tests fail against the current behavior where requirements are violated.

### Task 3.2: Make initialization transactional

- [ ] Initialize handles and validity flags to null or false.
- [ ] On every failure, delete resources in reverse order: ADC, QMC, MPU, then I2C bus.
- [ ] Return original ESP error codes and clear handles after cleanup.
- [ ] Add idempotent `staysys_sensors_deinit` for partial and complete states.
- [ ] Treat absent QMC as optional only after confirming its part/address; MPU and ADC failures remain fatal.
- [ ] Verify MPU identity and configuration before marking it ready.

### Task 3.3: Guard reads and stale data

- [ ] Require valid HAL, output pointers, and initialized handles before driver calls.
- [ ] Return `ESP_ERR_INVALID_ARG` for null arguments and `ESP_ERR_INVALID_STATE` for partial initialization.
- [ ] Clear QMC validity and output data after failed reads.
- [ ] Add null, absent-device, failed-read, and partial-init tests.

### Task 3.4: Centralize ADC and timing

- [ ] Replace independent GPIO definitions and hardcoded ADC channels with one board mapping.
- [ ] Validate that changed GPIOs cannot silently select another ADC channel.
- [ ] Initialize ADC calibration and use `adc_cali_raw_to_voltage`, with defined fallback behavior.
- [ ] Divide gyro sums by successful reads using `int64_t` accumulators and bounded oversampling.
- [ ] Reset jerk baselines per authenticated session and clamp piezo values before `uint16_t` conversion.
- [ ] Use `vTaskDelayUntil` or an equivalent absolute schedule and track overruns.

### Task 3.5: Make startup failures explicit

- [ ] Check both task creation return values and task handles.
- [ ] Replace uncontrolled aborts for recoverable sensor absence with logged degraded mode.
- [ ] Add startup tests for event-group, sensor, Bluetooth, and task-creation failures.

**Gate:** No initialization path leaks, failed reads publish no stale data, and partial reads do not bias gyro output.

## Phase 4: Release configuration

### Task 4.1: Reconcile flash and partitions

- [ ] Make PlatformIO, sdkconfig, and `partitions.csv` agree with confirmed physical flash size.
- [ ] If rollback is required, use two application slots that fit; otherwise remove misleading OTA metadata and document recovery.
- [ ] Create `scripts/validate_partitions.py` to reject overlap and verify the highest end offset fits flash.
- [ ] Run it against the current table and resolve the current 2 MB versus 3 MB contradiction.

### Task 4.2: Remove configuration drift

- [ ] Make CPU frequency authoritative in one layer and assert it in CI.
- [ ] Remove unused Wi-Fi, BLE, and other components from the Classic-Bluetooth production profile unless required.
- [ ] Separate development and production environments so insecure transport cannot be enabled accidentally.
- [ ] Document reproducible sdkconfig generation.

### Task 4.3: Add release security gates

- [ ] Create `scripts/check_release.py` that fails on `ESP_SPP_SEC_NONE`, fallback secrets, disabled secure boot, or disabled flash encryption in production configuration.
- [ ] Keep secure-boot and flash-encryption provisioning separate from ordinary development flashing.
- [ ] Scan source, binaries, maps, and command lines for credential literals.
- [ ] Ignore `build/`, `.pio/`, firmware binaries, maps, and local credentials.

## Phase 5: Validation and release

### Task 5.1: Automated validation

- [ ] Add malformed-frame, boundary-length, replay, forged-tag, NaN/infinity, huge-chunk, and fragmentation tests.
- [ ] Add parser properties for resynchronization and bounded memory.
- [ ] Add a byte-stream parser fuzz target asserting no unbounded allocation or crash.
- [ ] Run host tests for every protocol, Bluetooth, or serialization change.

### Task 5.2: Build validation

- [ ] Install the pinned PlatformIO platform in CI and run clean release builds.
- [ ] Inspect partition binary, flash arguments, firmware size, and forbidden-symbol scans.
- [ ] Confirm release output contains no shared source-level secret.

### Task 5.3: Hardware validation

- [ ] Create `docs/hardware-validation.md` recording board identity, firmware commit, and tool versions.
- [ ] Test pairing, invalid and valid proofs, reconnect, close-during-write, congestion, sensor disconnect, ADC calibration, and watchdog behavior.
- [ ] Test power loss during update and verify rollback or documented recovery.
- [ ] Record unresolved hardware-dependent failures instead of marking release ready.

## Final acceptance criteria

- Nearby unauthenticated clients cannot obtain telemetry.
- Proofs are nonce-bound, per-device, session-bound, replay-resistant, and constant-time verified.
- Telemetry frames reject forgery and replay.
- Bluetooth state and writes are synchronized without interrupt-disabled API calls.
- Sensor errors cannot leak resources or publish stale or biased data.
- Flash geometry, partitions, CPU frequency, SDK settings, and production security settings agree.
- Host tests, fuzzing, clean builds, release scans, and target hardware validation pass.

## Execution order

1. Complete Phase 0 and record hardware facts.
2. Execute Phase 1 and pass host crypto tests.
3. Execute Phase 2 and pass protocol/security gates.
4. Execute Phase 3 and pass sensor reliability gates.
5. Execute Phase 4 and pass release checks.
6. Execute Phase 5 before production deployment.
