# STASYS host parsing guide — Python

Audience: authors of the desktop app (`STASYS_PY`), CLI tools, and automated tests.

**Canonical code:** import from this repository’s [`tools/stasys_packet.py`](../tools/stasys_packet.py) and [`tools/stasys_proto.py`](../tools/stasys_proto.py). Unit tests in [`test/`](../test/) are the contract.

**Auth (text lines before binary):** [STASYS_AUTH_PROTOCOL_PYTHON.md](STASYS_AUTH_PROTOCOL_PYTHON.md) — do not reimplement HMAC unless you must; use `SppReceiver` or `auth_*` helpers.

---

## 1. One SPP byte stream, three frame families

After `OK\n`, firmware may interleave on the **same** Bluetooth SPP socket:

| Sync bytes | Length | Purpose |
|------------|--------|---------|
| `AA BB` | 36 | Legacy telemetry v1 (~100 Hz) |
| `AA BC` | 44 | Telemetry v2 (sequence + timestamp) |
| `AA 55` | 7 + payload | Framed protocol (commands, events, CRC-16) |

Rare on the legacy path (direct write from sensor task): `AA CC` — 31-byte inline shot frame; see [§7](#7-optional-legacy-shot-frame-aa-cc).

**Rule:** After each `0xAA`, branch on byte 2: `0xBB`, `0xBC`, or `0x55`. Do not scan only for `BB`.

Recommended approach: [`PacketParser.feed()`](../tools/stasys_packet.py) in `stasys_packet.py` (handles v1, v2, and demuxes framed `0x55` shot events into `parser.pending_shot_events`).

```python
from tools.stasys_packet import PacketParser, SppReceiver
from tools import stasys_proto as proto

parser = PacketParser()
for chunk in read_from_spp():
    packets = parser.feed(chunk)
    for pkt in packets:
        # pkt.packet_seq / pkt.timestamp_us set only for v2 (AA BC)
        ...
    for shot in parser.pending_shot_events:
        # dict from proto.decode_shot_detected — drain and clear when consumed
        ...
    parser.pending_shot_events.clear()
```

Desktop app shim: `STASYS_PY` loads the same module via [`tools/stasys_packet.py`](../../STASYS_PY/tools/stasys_packet.py) (path / `stasys-fw` package).

---

## 2. Telemetry v1 — `AA BB`, 36 bytes

| Offset | Size | Type | Field |
|-------:|-----:|------|-------|
| 0 | 2 | bytes | `0xAA 0xBB` |
| 2 | 24 | 6× `float32` LE | `ax, ay, az, gx, gy, gz` |
| 26 | 6 | 3× `int16` LE | `mag_x, mag_y, mag_z` |
| 32 | 2 | `uint16` LE | `piezo` |
| 34 | 1 | `uint8` | `battery` (0–100) |
| 35 | 1 | `uint8` | XOR checksum |

Checksum: `checksum = b[2] ^ b[3] ^ … ^ b[34]` (header and checksum byte excluded).

Struct layout for bytes 2..34: `struct.unpack("<6f3hHB", frame[2:35])`.

**Units on wire:** acceleration m/s², gyro rad/s; magnetometer and piezo are raw counts; battery percent.

```python
from tools.stasys_packet import parse_packet, encode_packet, Packet

frame = parse_packet(raw_36_bytes)
# or incremental: PacketParser().feed(chunk)
```

---

## 3. Telemetry v2 — `AA BC`, 44 bytes

Enabled when `RSP_CONFIG` reports `reserved[0]` (telemetry version) as `1` or `2` after `SET_CONFIG` (see [§6](#6-framed-commands-you-send)).

| Offset | Size | Type | Field |
|-------:|-----:|------|-------|
| 0 | 2 | bytes | `0xAA 0xBC` |
| 2 | 4 | `uint32` LE | `packet_seq` (monotonic per connection) |
| 6 | 4 | `uint32` LE | `timestamp_us` (`esp_timer_get_time()` at frame emit, µs since boot) |
| 10 | 24 | 6× `float32` LE | `ax..gz` (same units as v1) |
| 34 | 6 | 3× `int16` + `uint16` + `uint8` | mag, piezo, battery (same as v1 tail) |
| 43 | 1 | `uint8` | XOR of bytes 2..42 |

```python
from tools.stasys_packet import parse_packet_v2, encode_packet_v2, Packet, FRAME_V2_SIZE

pkt = parse_packet_v2(raw_44_bytes)
assert pkt.packet_seq is not None and pkt.timestamp_us is not None
```

**Timing:** Use `timestamp_us` for Mahony/filter Δt; do not assume fixed 10 ms when v2 is on. Gyro in v2 is the **last** oversample in the 10 ms window (v1 uses max-jerk sample / averaged gyro in firmware — treat v1 as nominal 100 Hz).

Tests: [`test/test_telemetry_v2.py`](../test/test_telemetry_v2.py), [`test/test_stasys_packet.py`](../test/test_stasys_packet.py) (`test_v2_round_trip_and_parser`).

---

## 4. Framed protocol — `AA 55` + CRC-16/CCITT

Used for session control, configuration, calibration, and shot **events** (`EVT_SHOT_DETECTED`, `EVT_SHOT_ANALYTICS`). Firmware sends these on the TX queue; they appear **between** telemetry frames on the inbound stream when you are only listening, and you issue commands on the **outbound** stream after auth.

**Frame:**

```text
[0..1]   AA 55
[2]      type (uint8)
[3..4]   payload_len (uint16 LE)
[5..5+N-1] payload (N = payload_len, N ≤ 64)
[5+N..6+N] CRC-16/CCITT LE over bytes [2 .. 5+N-1]
```

CRC: poly `0x1021`, init `0xFFFF`, no reflection, no final XOR — same as [`stasys_proto.crc16_ccitt`](../tools/stasys_proto.py).

```python
from tools import stasys_proto as proto

wire = proto.encode(proto.CMD_GET_INFO)
for pkt_type, payload in proto.decode_stream(buffer_after_auth):
    if pkt_type == proto.EVT_SHOT_DETECTED:
        shot = proto.decode_shot_detected(payload)
    elif pkt_type == proto.EVT_SHOT_ANALYTICS:
        analytics = proto.decode_shot_analytics(payload)
```

`decode_stream` is **stateless** on a byte buffer; keep a tail buffer for partial frames at the end. `PacketParser` already consumes inbound `AA 55` frames and queues shot events.

**Shot timing payload** (`EVT_SHOT_DETECTED`, type `0x12`, **40 bytes**, packed LE):

| Field | Type |
|-------|------|
| `timestamp_us` | `uint32` (confirm sample) |
| `break_timestamp_us` | `uint32` (trigger break anchor) |
| `break_sample_seq` | `uint32` |
| `packet_seq_at_confirm` | `uint32` |
| `shot_number`, `piezo_peak` | `uint16` ×2 |
| accel/gyro peaks | `int16` ×6 |
| mag | `int16` ×3 |
| `recoil_axis`, `recoil_sign` | `int8` ×2 |

```python
proto.decode_shot_detected(payload)  # see test_host_proto_helper.py
```

**Analytics payload** (`0x15`, 14 bytes): `struct "<IHHHhBB"` — see `decode_shot_analytics`.

Type constants: [`tools/stasys_proto.py`](../tools/stasys_proto.py) and [`components/stasys_proto/include/stasys_proto.h`](../components/stasys_proto/include/stasys_proto.h).

Feature bits in `RSP_INFO` (payload 18 bytes): `0x0040` legacy stream, `0x0080` calibrated, `0x0100` shot events, `0x0200` analytics, `0x0400` telemetry v2, `0x0800` shot timing.

---

## 5. Recommended receive loop (Python)

1. Open SPP (e.g. `pyserial`), 115200 nominal.
2. Run auth: `SppReceiver(port).authenticate()` or read lines until `OK` (see auth guide).
3. Append all post-handshake bytes to `PacketParser.feed()`.
4. For each `Packet`: push sensor tuple + optional `packet_seq`, `timestamp_us` into your telemetry ring.
5. For each `pending_shot_events` entry: set `break_timestamp_us` on your shot analyzer (desktop app does this in `ShotDetector`).
6. To command the device: write `proto.encode(CMD_*, payload)` on the same socket (framed outbound); read replies via `decode_stream` on accumulated RX bytes (or extend parser).

Live capture:

```text
python tools/stasys_packet.py --port COM7
python tools/stasys_packet.py --hex "aabb..." 
python -m unittest discover -s test
```

---

## 6. Framed commands you send

Encode with `stasys_proto.encode(type, payload)`.

| Command | Type | Typical payload |
|---------|------|-----------------|
| Start session | `0x01` | empty |
| Stop session | `0x02` | empty |
| Get info | `0x03` | empty |
| Get config | `0x04` | empty |
| Set config | `0x05` | 50-byte `stasys_pkt_config_t` |
| Calibrate | `0x23` | empty |

**`stasys_pkt_config_t` (50 bytes, packed):** thresholds, `data_mode` (`0` both, `2` events-only / no legacy telemetry), `device_name[20]`, `reserved[19]`.

**Telemetry version:** `reserved[0]` → `0` = v1 `BB` only, `1` = v2 `BC` only, `2` = both (default firmware behavior if unset).

Example — enable v2 only:

```python
import struct
from tools import stasys_proto as proto

cfg = bytearray(50)  # zeroed; set fields as needed
struct.pack_into("<H", cfg, 1, 800)   # piezo_threshold offset 1
struct.pack_into("<H", cfg, 3, 300)   # accel_threshold
cfg[19] = 1  # reserved[0] telemetry v2 only
ser.write(proto.encode(proto.CMD_SET_CONFIG, bytes(cfg)))
```

---

## 7. Optional legacy shot frame `AA CC`

31-byte XOR frame (parallel to framed `EVT_SHOT_DETECTED`). Spec mirror: [`test/test_shot_packet.py`](../test/test_shot_packet.py). Not parsed by `PacketParser` today; prefer framed `0x12` with break timing.

---

## 8. Related docs

- [tools/README.md](../tools/README.md) — COM port usage, v1 table (partial)
- [STASYS_AUTH_PROTOCOL_PYTHON.md](STASYS_AUTH_PROTOCOL_PYTHON.md) — handshake
- [hardware-validation.md](hardware-validation.md) — smoke test with `reserved[0]` and shot events

**Android counterpart:** [STASYS_PARSING_GUIDE_ANDROID.md](STASYS_PARSING_GUIDE_ANDROID.md)
