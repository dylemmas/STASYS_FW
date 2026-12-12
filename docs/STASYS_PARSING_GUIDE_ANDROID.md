# STASYS host parsing guide — Android / Flutter

Audience: mobile app engineers consuming Bluetooth Classic SPP from STASYS firmware.

**Wire spec:** [`stasys_proto.h`](../components/stasys_proto/include/stasys_proto.h), [`app_protocol.h`](../components/app_protocol/include/app_protocol.h). **Golden reference:** [`tools/stasys_packet.py`](../tools/stasys_packet.py), [`tools/stasys_proto.py`](../tools/stasys_proto.py).

**Auth (before binary):** [STASYS_AUTH_PROTOCOL.md](STASYS_AUTH_PROTOCOL.md). Use the **6-byte MAC from the `AUTH` line**, not a UI-formatted address.

**Python twin:** [STASYS_PARSING_GUIDE_PYTHON.md](STASYS_PARSING_GUIDE_PYTHON.md).

---

## 1. Connection lifecycle

1. Open RFCOMM SPP (service name `"STASYS"`).
2. Read text lines: `READY v=3`, then `AUTH <nonce> <mac>`.
3. Write `PROOF <hex>\n` (HMAC v3 — see auth doc).
4. Wait for `OK\n`.
5. All further reads are **raw bytes**. Append to a persistent buffer; never assume one read equals one frame.

`READY v=2` only: skip proof; binary may follow immediately (legacy).

---

## 2. Demux on the second sync byte

After `0xAA`, branch on `buf[1]`:

| Second byte | Frame length | Kind |
|-------------|--------------|------|
| `0xBB` | 36 | Telemetry v1 |
| `0xBC` | 44 | Telemetry v2 |
| `0x55` | `7 + payload_len` | Framed (CRC-16) |
| `0xCC` | 31 | Optional inline shot |
| other | — | Drop `buf[0]`, resync |

On XOR/CRC failure: drop one byte and search again.

---

## 3. Telemetry v1 (`AA BB`, 36 bytes)

Little-endian. Bytes 2–34: six `float32` (ax..gz), three `int16` mag, `uint16` piezo, `uint8` battery. Byte 35: XOR of bytes 2..34.

```kotlin
val bb = ByteBuffer.wrap(frame, 2, 33).order(ByteOrder.LITTLE_ENDIAN)
// six getFloat(), three getShort(), getShort() piezo (mask 0xFFFF), get() battery
```

Units: accel m/s², gyro rad/s; mag/piezo raw; battery 0–100. ~100 Hz nominal.

---

## 4. Telemetry v2 (`AA BC`, 44 bytes)

Bytes 2–5: `packet_seq` u32; 6–9: `timestamp_us` u32; then same sensor block as v1; byte 43 XOR of 2..42.

Enable via `SET_CONFIG`: 50-byte config, **`reserved[0]`** = `1` (v2 only) or `2` (v1+v2). Use `timestamp_us` for Δt; detect gaps with `packet_seq`.

---

## 5. Framed `AA 55`

`AA 55 | type u8 | len u16 LE | payload | crc16 u16 LE` — CRC over type+len+payload. Max payload 64.

**CRC-16/CCITT:** init `0xFFFF`, poly `0x1021`, same algorithm as [`stasys_proto.crc16_ccitt`](../tools/stasys_proto.py) / firmware.

**Events (device → app):** `0x10` session start (14 B), `0x11` stop (12 B), **`0x12` shot (40 B)**, `0x14` cal done (2 B), `0x15` analytics (14 B). Responses `0x80`–`0x85`.

**`EVT_SHOT_DETECTED` (40 B, packed LE):** `timestamp_us`, `break_timestamp_us`, `break_sample_seq`, `packet_seq_at_confirm` (each u32); `shot_number`, `piezo_peak` (u16); accel/gyro peaks (6× i16); mag (3× i16); `recoil_axis`, `recoil_sign` (i8). Align traces with **`break_timestamp_us`**.

**`EVT_SHOT_ANALYTICS` (14 B):** ts u32, shot u16, gyro_rms u16, jerk u16, mean_az i16, window_samples u8, reserved u8.

---

## 6. Sending framed commands

Encode like Python `stasys_proto.encode(type, payload)`. Typical: `GET_INFO (0x03)`, `SET_CONFIG (0x05)` with 50-byte blob, `START_SESSION (0x01)`. `RSP_INFO` feature bits include `0x0400` (telemetry v2) and `0x0800` (shot timing).

`data_mode`: `2` disables legacy `BB`/`BC` stream. `reserved[0]`: telemetry version as above.

---

## 7. Optional `AA CC` shot (31 B)

XOR frame; see [`test/test_shot_packet.py`](../test/test_shot_packet.py). Prefer framed `0x12` for break timing.

---

## 8. Checklist

- [ ] Auth v3 and batch `SALT`
- [ ] Demux BB / BC / 55 (+ optional CC)
- [ ] XOR + CRC validation
- [ ] Shot timing from `0x12`
- [ ] Compare against Python unit tests (`python -m unittest discover -s test`)

## 9. Related

[STASYS_AUTH_PROTOCOL.md](STASYS_AUTH_PROTOCOL.md), [tools/README.md](../tools/README.md), [hardware-validation.md](hardware-validation.md).
