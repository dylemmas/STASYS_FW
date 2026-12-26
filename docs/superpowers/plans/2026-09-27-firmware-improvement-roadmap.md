# STASYS Firmware Improvement Roadmap

**Last updated:** 2026-12-26

> **For agentic workers:** Use the subsystem plans in this directory as the executable work breakdown. Do not implement later phases before the acceptance gates of earlier phases pass.

## Recommended order

1. **Containment:** stop deployment, disable insecure discoverability, remove unconditional authentication, and resolve the flash-size contradiction.
2. **Security protocol:** implement nonce/HMAC authentication, per-device provisioning, encrypted pairing, authenticated frames, replay protection, and serialized TX.
3. **Runtime correctness:** make sensor initialization transactional, validate handles, correct successful-read accounting, invalidate stale data, calibrate ADC, and make task timing bounded.
4. **Release engineering:** reconcile partitions and SDK settings, add release security gates, fuzz malformed input, and complete hardware validation.

## Dependency gates

- Do not call authentication complete until invalid proofs, replays, reconnects, and second connections are rejected.
- Do not call frame integrity complete until forged payloads and duplicate counters are rejected.
- Do not call sensor correctness complete until partial-read, sensor-absence, ADC-calibration, and timing-overrun tests pass.
- Do not call production release ready until flash geometry, secure boot, flash encryption, OTA recovery, and artifact scanning are validated on the target board.

## Plans

- [Security and protocol hardening](2026-09-27-firmware-security-protocol-plan.md)
- [Runtime reliability](2026-09-27-firmware-runtime-reliability-plan.md)
- [Release engineering and validation](2026-09-27-firmware-release-engineering-plan.md)
