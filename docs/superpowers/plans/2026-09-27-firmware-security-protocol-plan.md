# Firmware Security and Protocol Hardening Implementation Plan

**Last updated:** 2026-12-26

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace bypassable Bluetooth authentication and unauthenticated telemetry with a nonce-bound, per-device authenticated session.

**Architecture:** Keep Classic Bluetooth SPP as transport, but require authenticated and encrypted SSP pairing. Use an explicit per-connection state machine: the device creates a fresh nonce, the client returns an HMAC proof over a versioned transcript, and only a constant-time match enables telemetry. Send frames through a single-owner TX queue with a session counter and authenticated integrity.

**Tech Stack:** ESP-IDF Classic Bluetooth SPP, mbedTLS HMAC-SHA-256, ESP32 hardware random source, FreeRTOS queues, Python host tests.

## File map

- Modify `src/main.cpp` for pairing, connection/session state, authentication, timeout, and TX ownership.
- Modify `components/app_protocol/include/app_protocol.h` for versioned authentication and frame interfaces; remove the source-level secret.
- Modify `components/app_protocol/app_protocol.cpp` for HMAC, constant-time comparison, authenticated serialization, and checked cleanup.
- Modify `tools/stasys_packet.py` for the matching handshake and bounded authenticated parser.
- Modify `test/test_stasys_packet.py` and create `test/test_auth_protocol.py` for interoperability and negative cases.
- Modify `sdkconfig.defaults` and the generated production configuration through the supported ESP-IDF workflow.

## Tasks

### Task 1: Freeze the wire contract

- [ ] Define exact authentication messages, maximum sizes, transcript bytes, domain labels, and frame layout in the header and Python module.
- [ ] Define rejection behavior for unknown versions, oversized lengths, malformed proofs, duplicate counters, and non-finite values.
- [ ] Add failing host tests for exact transcripts, boundaries, malformed messages, and replayed counters.

### Task 2: Implement cryptographic primitives

- [ ] Replace `STASYS_SECRET_KEY` with a per-device key-loading interface. Production builds must have no fallback literal.
- [ ] Implement `staysys_auth_proof(key, key_len, transcript, transcript_len, output[32])` using mbedTLS HMAC-SHA-256.
- [ ] Check every mbedTLS return code, zeroize temporary material, and clean contexts exactly once.
- [ ] Add known-vector, wrong-key, changed-nonce, changed-identity, and truncated-proof tests.

### Task 3: Implement the authentication state machine

- [ ] Add `DISCONNECTED`, `WAITING_FOR_PROOF`, and `AUTHENTICATED` states.
- [ ] On every open, clear prior state, increment a connection generation, reject a second active connection, and generate a fresh random nonce.
- [ ] Add a deadline, failed-attempt limit, disconnect-on-failure, and connection/session binding.
- [ ] Authenticate only after a correctly sized proof compares in constant time.
- [ ] Preserve bytes after the authentication line so a coalesced first frame is not lost.
- [ ] Test fragmentation, coalescing, wrong proofs, expiry, replay, reconnect, and exact maximum lengths.

### Task 4: Secure and serialize Bluetooth transport

- [ ] Replace `ESP_SPP_SEC_NONE` with authenticated and encrypted SSP pairing and document the passkey/provisioning policy.
- [ ] Disable general discoverability after provisioning, with a documented factory enrollment mode.
- [ ] Funnel all writes through one TX task and queue. Remove Bluetooth calls from critical sections.
- [ ] Check every write result and invalidate the connection generation on failure.
- [ ] Test close-during-write, congestion, queue-full, reconnect, and second-open behavior.

### Task 5: Authenticate telemetry frames

- [ ] Add a per-session monotonic counter and authenticate header plus payload with AEAD or a domain-separated session MAC.
- [ ] Reject duplicate and out-of-window counters.
- [ ] Update Python parsing to verify authentication before decoding and cap input before buffer extension.
- [ ] Test forged bytes, recomputed XOR, truncation, replay, reordering, NaN, infinity, and oversized chunks.

### Task 6: Remove credential leakage

- [ ] Remove the normal-operation `--secret` CLI argument and prevent secrets, proofs, and derived material from logs.
- [ ] Add secret scanning for source, binaries, map files, command lines, and production fallback keys.
- [ ] Add `build/`, generated firmware artifacts, and local credentials to `.gitignore`.

## Acceptance criteria

- Arbitrary client input never reaches authenticated state.
- Only the correct per-device key, nonce, identity, and connection generation produce a valid proof.
- Replayed proofs and frames fail.
- No Bluetooth API runs with interrupts disabled.
- Host tests cover malformed, fragmented, replayed, and non-finite input.
- Production firmware contains no shared source-level secret.
