# STASYS Bluetooth Auth Protocol (v3) — Python Guide

**Last updated:** 2026-12-26

App-layer HMAC challenge-response before binary sensor frames are sent.
Bluetooth SPP stays open (`ESP_SPP_SEC_NONE`); only authenticated clients get
telemetry.

This is the desktop Python integration and agent handoff guide for the
`refactor/simplify-esp32` firmware branch. It targets firmware release
`0x00010002` and authentication protocol v3. The canonical wire specification
is [STASYS_AUTH_PROTOCOL.md](STASYS_AUTH_PROTOCOL.md), particularly
[section 7: sensor calibration](STASYS_AUTH_PROTOCOL.md#7-android-sensor-calibration).

> **Start here when adapting an existing Python client.** The firmware now
> owns stationary gyroscope calibration and persistence. The client owns
> the user's workflow and status display. Authentication and legacy frame
> layouts are unchanged; the client must also receive framed replies.
>
> [tools/stasys_packet.py](../tools/stasys_packet.py) contains authentication
> and the legacy telemetry decoder.
> [tools/stasys_proto.py](../tools/stasys_proto.py) contains the framed
> command encoder, CRC and calibration response decoders. Neither is a
> complete mixed-stream calibration controller. See
> [Calibration integration](#calibration-integration) and
> [Agent implementation and acceptance checklist](#agent-implementation-and-acceptance-checklist).

## Handshake lines

All text lines end with `\n`. A trailing `\r` is ignored, so `\r\n` is accepted.

| Direction | Line | Meaning |
|-----------|------|---------|
| Firmware → App | `READY v=3\n` | Protocol version (sent once, at connection open) |
| Firmware → App | `AUTH <64-hex-nonce> <12-hex-mac>\n` | Challenge |
| App → Firmware | `PROOF <64-hex-hmac>\n` | Response |
| Firmware → App | `OK\n` | Success — stream may start |
| Firmware → App | `FAIL\n` | Bad proof (sent on attempts 1 and 2 only) |

Parameters:

- Nonce: 32 random bytes (`esp_fill_random()` on device), hex-encoded (64 chars).
  Fresh for every connection, and never re-issued after a `FAIL`.
- MAC: 6-byte Bluetooth MAC (`ESP_MAC_BT`), hex-encoded (12 chars). **Use these
  bytes verbatim** — do not re-parse from a formatted display string.
- Proof: 32-byte HMAC-SHA-256, hex-encoded (64 chars).
- Handshake timeout: 10 s per connection; 3 failed proofs → disconnect.

## Constants

Python names as defined in `tools/stasys_packet.py`:

| Name | Value | Meaning |
|------|-------|---------|
| `AUTH_VERSION` | `3` | Value after `READY v=` |
| `AUTH_DOMAIN` | `b"STASYS-AUTH/v3"` | 14 bytes, no NUL terminator |
| `AUTH_NONCE_SIZE` | `32` | Nonce bytes from the `AUTH` line |
| `AUTH_MAC_SIZE` | `6` | MAC bytes from the `AUTH` line |
| `AUTH_TRANSCRIPT_SIZE` | `52` | `14 + 6 + 32` |
| `AUTH_PROOF_SIZE` | `32` | HMAC-SHA-256 output |
| `FRAME_SIZE` | `36` | Binary sensor frame |
| `PAYLOAD_FORMAT` | `"<6f3hHB"` | `struct` format for bytes 2..34 |

## Cryptography

**Device key**

```text
device_key = HMAC-SHA-256(key = SALT[32], message = BT_MAC[6])
```

**Transcript (52 bytes)**

| Offset | Length | Content |
|--------|--------|---------|
| 0..13 | 14 | ASCII `STASYS-AUTH/v3` (no NUL) |
| 14..19 | 6 | MAC from `AUTH` line |
| 20..51 | 32 | Nonce from `AUTH` line |

**Proof**

```text
proof = HMAC-SHA-256(key = device_key, message = transcript)
```

Python (standard library only):

```python
import hashlib
import hmac

AUTH_DOMAIN = b"STASYS-AUTH/v3"   # 14 bytes, no NUL terminator


def derive_device_key(salt: bytes, mac: bytes) -> bytes:
    """HMAC-SHA-256(salt, mac) -> 32-byte per-device key."""
    return hmac.new(salt, mac, hashlib.sha256).digest()


def build_transcript(mac: bytes, nonce: bytes) -> bytes:
    """52 bytes: 14-byte domain || 6-byte MAC || 32-byte nonce."""
    return AUTH_DOMAIN + mac + nonce


def compute_proof(salt: bytes, mac: bytes, nonce: bytes) -> bytes:
    device_key = derive_device_key(salt, mac)
    return hmac.new(device_key, build_transcript(mac, nonce), hashlib.sha256).digest()
```

The shared salt must match the firmware's `STASYS_AUTH_SALT` for the build you
are targeting. The development salt is `bytes(range(32))`.

## Using the bundled implementation

`tools/stasys_packet.py` provides the existing authentication and telemetry
building blocks. Import from the repository root (or make the helpers
importable from the desktop client's environment):

```python
from tools.stasys_packet import (
    DEV_AUTH_SALT,          # bytes(range(32)) — development salt
    SppReceiver,            # handshake + packet stream
    PacketParser,           # standalone frame resynchronizer
    Packet,                 # decoded frame dataclass
    AuthHandshakeError,     # raised when the handshake fails
    auth_derive_key,        # HMAC-SHA-256(salt, mac)
    auth_transcript,        # 52-byte transcript
    auth_proof,             # HMAC-SHA-256(device_key, transcript)
)
```

`SppReceiver.authenticate()` performs the whole `READY` → `AUTH` → `PROOF` → `OK`
state machine; `SppReceiver.read_packets()` calls it automatically if it has not
run yet. The salt defaults to `DEV_AUTH_SALT` and can be overridden:

```python
receiver = SppReceiver(port, salt=my_salt)
```

Use this receiver for a bounded telemetry smoke test only. Its
`read_packets(limit=...)` returns a list, not a continuous iterator of
incoming packets, and its parser skips other frame types. Do not use it as
the receive loop of a calibration-capable application. Instead, reuse the
authentication helpers with the client's single connection reader and
mixed-frame parser. Preserve any binary bytes received with the final
authentication line.

## Standalone handshake

If you are wiring the handshake into your own reader, this is the whole
exchange. `read_line()` returns one line as a `str` — ASCII-decoded, newline
removed — and `write()` takes `bytes`.

```python
import hashlib
import hmac
import re

AUTH_LINE = re.compile(r"^AUTH ([0-9a-fA-F]{64}) ([0-9a-fA-F]{12})$")


def handshake(read_line, write, salt: bytes) -> None:
    """Complete the STASYS v3 handshake. Raises RuntimeError on failure."""
    ready = read_line().strip()
    if ready != "READY v=3":
        raise RuntimeError(f"unsupported greeting: {ready!r}")

    challenge = AUTH_LINE.match(read_line().strip())
    if challenge is None:
        raise RuntimeError("expected an AUTH challenge line")

    nonce = bytes.fromhex(challenge.group(1))
    mac = bytes.fromhex(challenge.group(2))   # use these 6 bytes verbatim

    device_key = hmac.new(salt, mac, hashlib.sha256).digest()
    transcript = b"STASYS-AUTH/v3" + mac + nonce
    proof = hmac.new(device_key, transcript, hashlib.sha256).digest()

    write(b"PROOF " + proof.hex().encode("ascii") + b"\n")

    result = read_line().strip()
    if result != "OK":
        raise RuntimeError(f"authentication failed: {result!r}")
```

## Live COM-port usage

On Windows, use the **outgoing** Bluetooth COM port for the STASYS device. Do
not use the USB COM port used by PlatformIO for flashing and firmware logs.
Install the optional serial dependency:

```text
python -m pip install pyserial
```

Read a bounded sample of live packets as JSON (use the actual outgoing
COM port):

```text
python tools/stasys_packet.py --port COM7 --count 10
```

Specify `--count` for this diagnostic: without a limit, the current helper
accumulates packets instead of printing each one as it arrives. For a
calibration-capable app, use the single continuously running mixed-stream
reader described below rather than a second diagnostic connection.

The default 115200 baud value is nominal for a virtual Bluetooth COM port. The
receiver treats the connection as an arbitrary byte stream and handles
fragmented reads, multiple frames in one read, and resynchronization.

Using it from your own code:

```python
import serial
from tools.stasys_packet import SppReceiver

port = serial.Serial("COM7", baudrate=115200, timeout=1.0)
try:
    receiver = SppReceiver(port)          # uses DEV_AUTH_SALT by default
    for packet in receiver.read_packets(limit=10):
        print(packet)
finally:
    port.close()
```

## Binary frames (unchanged)

After `OK\n`, the default stream targets 100 Hz for 36-byte telemetry.
It may also carry 31-byte `AA CC` events and variable-length `AA 55` frames.
See the [stream layout](STASYS_AUTH_PROTOCOL.md#6-after-ok-stream-contents).
The bundled `PacketParser` extracts `AA BB` telemetry only.

| Bytes | Field |
|-------|-------|
| 0..1 | `0xAA 0xBB` |
| 2..25 | six float32 accel/gyro |
| 26..31 | three int16 mag |
| 32..33 | uint16 piezo |
| 34 | uint8 battery |
| 35 | XOR checksum of bytes 2..34 |

Acceleration is in m/s² and gyroscope in rad/s; magnetometer and piezo values
are raw sensor counts; battery is a percentage.

Telemetry arrives in the firmware's calibrated units. The existing mount
mode transforms the accelerometer axes only; gyro and magnetometer use
their native sensor axes. Keep the existing units and conventions at the
transport boundary.

For mixed streams, accumulate bytes; distinguish all three headers; validate
each candidate before dispatch; do not treat each SPP read as one frame.

## Parsing frames in Python

A single 36-byte frame:

```python
import struct

PAYLOAD_FORMAT = "<6f3hHB"   # 33 payload bytes, little endian
FRAME_SIZE = 36


def parse_frame(frame: bytes) -> dict:
    if len(frame) != FRAME_SIZE or frame[:2] != b"\xAA\xBB":
        raise ValueError("not a STASYS frame")

    checksum = 0
    for value in frame[2:35]:
        checksum ^= value
    if checksum != frame[35]:
        raise ValueError("checksum mismatch")

    ax, ay, az, gx, gy, gz, mag_x, mag_y, mag_z, piezo, battery = struct.unpack_from(
        PAYLOAD_FORMAT, frame, 2
    )
    return {
        "ax": ax, "ay": ay, "az": az,
        "gx": gx, "gy": gy, "gz": gz,
        "mag_x": mag_x, "mag_y": mag_y, "mag_z": mag_z,
        "piezo": piezo, "battery": battery,
    }
```

For a telemetry-only diagnostic, the existing parser resynchronizes on the
`AA BB` header:

```python
from tools.stasys_packet import PacketParser

parser = PacketParser()
for chunk in byte_stream:
    for packet in parser.feed(chunk):
        print(packet)

print(parser.discarded_bytes, parser.checksum_errors)
```

`PacketParser.feed()` returns every complete, checksum-valid frame available
after the chunk, and keeps any incomplete tail for the next call. On a
checksum failure it advances one byte and searches again, so a corrupt frame
containing its own `AA BB` header does not swallow the next valid frame.
`discarded_bytes` and `checksum_errors` count resyncs and checksum rejects.
It has a bounded internal buffer (144 bytes by default), and it may discard
valid frames from large input chunks. This parser is not the dispatcher for
the multiplexed stream. Use the documented mixed-frame approach below for
the app.

## Development test vector

```text
SALT       = 00 01 02 ... 1f  (32 bytes)
BT_MAC     = aa bb cc dd ee ff
nonce      = 00 01 02 ... 1f  (32 bytes)
transcript = 5354415359532d415554482f7633aabbccddeeff000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f
device_key = 9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f
proof      = ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9
```

Recompute it before touching hardware:

```python
import hashlib
import hmac

salt = bytes(range(32))
mac = bytes([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF])
nonce = bytes(range(32))

device_key = hmac.new(salt, mac, hashlib.sha256).digest()
transcript = b"STASYS-AUTH/v3" + mac + nonce
proof = hmac.new(device_key, transcript, hashlib.sha256).digest()

assert device_key.hex() == "9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f"
assert proof.hex() == "ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9"
```

## Python integration checklist

1. Open the outgoing Bluetooth COM port.
2. Read lines until `READY v=3`.
3. Read the `AUTH` line; decode the nonce (32 B) and identity (6 B).
4. Load the same 32-byte salt as the firmware.
5. Compute `PROOF` and write `PROOF <hex>\n`.
6. Wait for `OK\n` (or handle `FAIL\n` / timeout).
7. Only then parse binary frames from the same byte stream.
8. Query firmware capabilities with `GET_INFO` and read calibration status.
9. Route calibration responses independently of normal telemetry via the
   single mixed-frame reader.

`SppReceiver` in `tools/stasys_packet.py` implements the authentication state
machine and rejects any greeting whose version is not `3`. Its
telemetry-only `read_packets()` method does not implement steps 8–9.

If the software explicitly supports an older release with
`READY v=2\n`, that legacy protocol has no `AUTH` line. Keep that compatibility
path separate; never downgrade after a failed v3 proof. Current firmware
always greets with `READY v=3\n` and requires the proof. Calibration detail
support is determined by the firmware feature bit, not the auth version.

## Calibration integration

### Responsibilities and compatibility

Quick calibration is a **stationary gyroscope calibration**, not a complete
IMU or magnetometer calibration. Place the standalone device on a stable
surface in any stationary orientation. The firmware settles, collects
samples, validates stillness and saves the accepted gyroscope offsets to
NVS. Its nominal duration is about 3.5 seconds plus sensor and flash overhead.

| Firmware responsibility | Python client responsibility |
|-------------------------|------------------------------|
| Read sensors, validate stationary samples, calculate and apply offsets | Instruct the user, request calibration and display progress/results |
| Save accepted settings and quality in NVS | Read back device state, distinguish successful, failed and unconfirmed attempts |
| Keep existing accel biases, mag offsets, mount mode and factory flag | Preserve existing data handling and recording files |
| Pause normal telemetry while calibrating | Pause the graph, mark a gap and keep receiving control replies |

Do not subtract the stored offsets a second time. A local display-zero
operation must not start device calibration or write device settings.
Accelerometer calibration and magnetic offset setup are independent
operations; quick calibration does not change them or establish their
accuracy. A legacy accelerometer bias may still reflect the previous
flat-orientation assumption.

The device stores the new versioned record in NVS namespace `calib`, key
`record_v1`; old keys provide a migration fallback. The active calibration
and measured saved quality can survive reboot. The last attempt ID and
result cannot. Unknown saved quality is 0, even when existing calibration
is active. Quality measures stationary sample consistency, not accuracy
in percent. No migration erase is required; a downgrade can read older
settings from the legacy keys.

### Single-reader mixed-stream adapter

Keep the current serial/RFCOMM connection and use exactly one read owner,
one persistent receive buffer and one serialized command writer. After
authentication, three frame types share the stream:

| Header | Total bytes | Validation | Dispatch |
|--------|-------------|------------|----------|
| `AA BB` | 36 | XOR bytes 2–34 | `stasys_packet.parse_packet(frame)` |
| `AA CC` | 31 | XOR bytes 2–29 | Existing legacy event handler |
| `AA 55` | 7 + payload length | CRC-16/CCITT-FALSE | Command response / event handler |

For `AA 55`, the layout is `AA 55 | type:u8 | len:u16 LE | payload | CRC:u16 LE`.
The maximum payload is 64 bytes. The CRC covers the type, both length bytes
and payload (not the sync or CRC), with polynomial 0x1021, initial value
0xffff, no reflection and no final XOR. Use `stasys_proto.encode()` when
sending. Keep normal telemetry enabled if the existing graph needs it;
`data_mode=2` disables the legacy streams.

The following reference adapter demonstrates transport framing only. Reuse
the existing client's parser if it already meets these requirements. It
returns whole validated frames so that existing handlers can remain intact.
Do **not** run this adapter and a separate telemetry reader on the serial
port. `stasys_proto.decode_stream(buffer)` is useful for complete captures
and validated frames, but is stateless and does not retain partial reads.

```python
from tools import stasys_proto as proto
from tools.stasys_packet import parse_packet


class MixedFrameParser:
    def __init__(self):
        self.buffer = bytearray()

    def feed(self, chunk: bytes):
        self.buffer.extend(chunk)
        frames = []
        b = self.buffer
        while b:
            if b[0] != 0xAA:
                del b[0]
                continue
            if len(b) < 2:
                break
            tag = b[1]
            if tag == 0xBB:
                size = 36
            elif tag == 0xCC:
                size = 31
            elif tag == 0x55:
                if len(b) < 5:
                    break
                length = int.from_bytes(b[3:5], "little")
                if length > proto.MAX_PAYLOAD:
                    del b[0]
                    continue
                size = 7 + length
            else:
                del b[0]
                continue

            if len(b) < size:
                break  # Retain incomplete frame (or split sync) for next read.
            frame = bytes(b[:size])
            if tag == 0x55:
                valid = proto.crc16_ccitt(frame[2:-2]) == int.from_bytes(
                    frame[-2:], "little"
                )
            else:
                checksum = 0
                for value in frame[2:-1]:
                    checksum ^= value
                valid = checksum == frame[-1]

            if not valid:
                del b[0]  # Resync one byte at a time, not by candidate size.
                continue
            del b[:size]
            frames.append((tag, frame))
        return frames
```

Dispatch `0xBB` through `parse_packet(frame)`; forward `0xCC` to the
existing event handler without altering it. For `0x55`, use
`frame[2]` as the response/event type and `frame[5:-2]` as the payload.
Type and payload length must be validated again before unpacking a particular
message. Skip unknown valid frame types without resetting the stream.

On the Python side, a short empty pyserial read may be a normal read timeout,
especially during calibration. Handle it in the connection loop, rather than
treating it as a failed calibration. An actual serial exception or confirmed
link closure requires reconnecting. Clear parser and pending query state on
reconnect. Run port I/O and response deadlines outside the GUI thread;
dispatch immutable status updates through the GUI's existing signal or
queue mechanism. Never sleep or block the GUI while waiting for calibration.
Avoid storing calibration gaps as fabricated zero-valued samples.

### Capability discovery and wire commands

After `OK\n`, send `GET_INFO` (`0x03`, empty payload). `RSP_INFO` (`0x81`)
is 14 bytes, with firmware version (uint32 LE) at offset 0 and feature bits
(uint16 LE) at offset 9. The other fields are hardware revision at 4
(uint8), build timestamp at 5 (uint32 LE), IMU identity at 11 (uint8), and
two reserved bytes at 12–13.

Test feature bit `0x0400` (`FEATURE_CAL_DETAIL`) for the new detail query;
do not compare the whole feature word or infer it from the auth version.
Bit `0x0080` (`FEATURE_CALIBRATED`) means an existing calibration is active.
A device without the detail bit uses the legacy status path below.

| Direction | Type | Payload | Meaning |
|-----------|------|---------|---------|
| App → FW | `0x23 CALIBRATE_START` | 0 bytes | Start quick calibration |
| App → FW | `0x24 CALIBRATE_STATUS` | 0 bytes | Query legacy status |
| App → FW | `0x26 GET_CALIBRATION` | 0 bytes | Read stored settings |
| App → FW | `0x28 CAL_DETAIL` | uint32 LE request ID | Query detailed state |
| FW → App | `0x83 RSP_ACK` | 2 bytes | command ID, status; `23 00` accepts start |
| FW → App | `0x84 RSP_CAL_STATUS` | 3 bytes | quality, active, busy |
| FW → App | `0x14 EVT_CALIBRATION_DONE` | 2 bytes | quality, active |
| FW → App | `0x85 RSP_CALIBRATION` | 23 bytes | Stored settings |
| FW → App | `0x86 RSP_CAL_DETAIL` | 13 bytes | Detailed state |
| FW → App | `0x80 RSP_ERROR` | 33 bytes | Error code and message |

The ACK only acknowledges acceptance; neither status query returns an
additional ACK. An error frame contains one uint8 code followed by a
32-byte NUL-padded message, with no originating command ID. Serialize
state-changing requests, and finish handling their replies before starting
unrelated requests that could also yield errors.

### Python command and response helpers

Reuse the checked-in helpers; the following imports and examples are
executable without hardware. `send_bytes` in the desktop app should send
these complete encoded bytes through its serialized writer.

```python
import struct
from tools import stasys_proto as proto

get_info = proto.encode(proto.CMD_GET_INFO)
start = proto.encode(proto.CMD_CALIBRATE_START)
legacy_status = proto.encode(proto.CMD_CALIBRATE_STATUS)
readback = proto.encode(proto.CMD_GET_CALIBRATION)


def supports_cal_detail(payload: bytes) -> bool:
    if len(payload) != 14:
        raise ValueError("invalid RSP_INFO length")
    features = struct.unpack_from("<H", payload, 9)[0]
    return bool(features & proto.FEATURE_CAL_DETAIL)


def matching_detail(payload: bytes, expected_request_id: int):
    if len(payload) != 13:
        raise ValueError("invalid RSP_CAL_DETAIL length")
    status = proto.decode_cal_detail(payload)
    if status["request_id"] != expected_request_id:
        return None  # A late reply belongs to an older query.
    return status


assert get_info == bytes.fromhex("aa 55 03 00 00 cc 95")
assert start == bytes.fromhex("aa 55 23 00 00 0a 13")
assert legacy_status == bytes.fromhex("aa 55 24 00 00 9a 96")
assert readback == bytes.fromhex("aa 55 26 00 00 fa f8")
assert proto.command_cal_detail(0x12345678) == bytes.fromhex(
    "aa 55 28 04 00 78 56 34 12 ce da"
)
reply = bytes.fromhex(
    "aa 55 86 0d 00 00 64 01 64 01 01 00 00 00 78 56 34 12 9e 4c"
)
kind, payload = next(proto.decode_stream(reply))
assert kind == proto.RSP_CAL_DETAIL
detail = matching_detail(payload, 0x12345678)
assert detail["phase"] == 0 and detail["result"] == 1
assert detail["progress"] == 100 and detail["saved_quality"] == 100
assert detail["is_calibrated"] == 1 and detail["attempt_id"] == 1
assert matching_detail(payload, 0x12345679) is None
```

These vectors describe simulated messages, not default quality or progress
values. Actual values must come from the device.

Detailed reply layout (`<BBBBBII`):

| Offset | Field | Values |
|--------|-------|--------|
| 0 | phase | 0 idle, 1 settling, 2 sampling, 3 validating, 4 saving |
| 1 | progress | 0–100, measured firmware progress |
| 2 | result | 0 none, 1 success, 2 motion/invalid stationary reading, 3 insufficient reads, 4 storage error |
| 3 | saved_quality | 0 unknown; 1–100 last successful quality |
| 4 | is_calibrated | 0 inactive, 1 active (user or factory flag) |
| 5–8 | attempt_id | uint32 LE; increments on accepted start, resets on reboot |
| 9–12 | request_id | uint32 LE; echoed query ID |

`GET_CALIBRATION` returns the existing packed `<10hBBB` structure:
accelerometer XYZ biases, gyro XYZ biases and magnetic XYZ offsets (int16
sensor counts), reserved temperature coefficient (int16), mount mode
(0–6), user-calibrated flag and factory-calibrated flag (uint8). Validate
exactly 23 payload bytes before using `proto.decode_calibration(payload)`.
Use these for readback/diagnostics, not for correcting telemetry again.
Existing advanced mount and magnetometer settings remain separate; keep
them disabled while recording or calibrating. See the canonical protocol
for their command contracts.

### Calibration controller state machine

Maintain connection/authentication state, capability flags, latest confirmed
device snapshot, pending start, expected attempt ID, outstanding query ID
and deadlines separately from UI labels and saved recordings.

1. **Connect:** authenticate; query `GET_INFO`, followed by a fresh
   `CAL_DETAIL` (or legacy status). Display stored calibration separately
   from the last attempt outcome. If already busy, follow the running
   operation rather than sending another start.
2. **Prepare:** stop local recording and explicitly finish any active
   firmware session with `STOP_SESSION` (`0x02`). Wait for confirmation;
   do not assume stopping a local graph stops a device session. Obtain a
   current idle detail snapshot before enabling the Start calibration
   button. Ask the user to place the standalone sensor on a stable surface.
3. **Start once:** on explicit user action remember the previous attempt
   ID, compute `expected_attempt = (previous_attempt + 1) & 0xffffffff`,
   send `0x23` once and mark acceptance pending. `23 00` is acceptance
   only. Disable recording, repeated starts and advanced settings.
4. **Poll:** request `CAL_DETAIL` every 250–500 ms as replies permit, using
   one outstanding query. Generate a fresh uint32 request ID for each
   query (e.g., a counter seeded randomly on app startup). Match the echoed
   ID before using a response. Pause graph updates during the operation
   and keep the reader running; a pre-calibration telemetry frame can
   still be in flight. Reconcile a lost ACK with a fresh matching attempt
   snapshot on the same uninterrupted connection; never resend Start
   automatically.
5. **Resolve:** a nonzero phase means busy. Only confirm the requested
   operation when the expected attempt ID matches, phase is 0 and the
   result is terminal (1–4). The `0x14` event is advisory and can arrive
   before the worker returns to idle or be lost. Re-query rather than
   finalizing from that event. Read back settings if needed, then resume
   graph updates with a gap marker. A failure may leave old calibration
   active and the previous saved quality intact; preserve existing app
   data. Enable a new attempt only when the current state is known idle.
6. **Timeout:** use monotonic deadlines. Expire an unanswered query ID
   and issue a fresh query. After 15 seconds (a UI policy, not a firmware
   execution limit) show delayed/unconfirmed and keep polling while
   connected. Do not claim failure or success from elapsed time.
7. **Reconnect:** abandon outstanding request IDs and mark the old result
   unconfirmed. Re-authenticate, discover capabilities again and query
   current state using new IDs. Calibration may continue without Bluetooth.
   Resume observing if busy. Confirm the prior request only if the
   attempt can be identified reliably; IDs reset on reboot and can repeat.
   Otherwise show the current stored state without claiming a new success.
   Closing the calibration window does not cancel the firmware operation.

Suggested UI states: disconnected, checking device, ready/previously
calibrated, starting, settling, sampling, validating, saving, succeeded,
failed and delayed/unconfirmed. Show an indeterminate indicator until the
first valid detailed response. Display saved quality separately; never
manufacture a percentage from elapsed time.

| Reply | Client action |
|-------|---------------|
| `RSP_ERROR 0x02` | Stop the active session before attempting calibration |
| `RSP_ERROR 0x0b` | Already busy; query status, do not start again |
| `RSP_ERROR 0x0e` | Sensor/calibration service unavailable; report error |
| `RSP_ERROR 0x01` | Check request payload and client protocol |
| Result 1 | Quick calibration succeeded |
| Result 2 | Stationary readings were unstable; offer manual retry |
| Result 3 | Insufficient sensor reads; report sensor issue |
| Result 4 | Save failed; report error and keep prior active settings |

Unknown responses must not be interpreted as success. On a storage error or
power interruption, query the current device state after a restart.

### Older firmware fallback

When the advertised feature bit `0x0400` is absent, use the legacy query
`0x24` and its `0x84` three-byte reply, with `0x14` as an optional
completion notification. Use one outstanding status request at a time and
indeterminate progress. These frames have no attempt/request IDs or detailed
failure reasons.

On the current firmware, legacy quality is 0 while busy, after a failure,
or when unknown; a nonzero completion-event quality means a successful
attempt. Older firmware may report an estimated/default quality rather
than measured quality. Do not label that value as measured accuracy. Check
idle via status; do not treat the active flag alone as new success. If a
legacy result cannot be reliably associated with the current attempt, show
unconfirmed/current saved state instead of guessing.

## Agent implementation and acceptance checklist

Before editing the Python application, inspect its actual source tree. This
firmware repository supplies protocol helpers and examples, not the desktop
application source. Adapt the existing implementation; do not assume
particular module names or rewrite the UI, database or unrelated analysis.

1. Locate the connection/authentication layer, byte parser, command writer,
   GUI calibration action, app/device recording lifecycle and existing
   tests. Identify any existing software-side bias subtraction and
   display-zero behavior.
2. Preserve the v3 handshake and compatibility paths. Add shared mixed-frame
   dispatch and response validation; reuse the provided helper functions
   or port their exact wire behavior if importing is impractical.
3. Add capability discovery, calibration state/polling and separate stored
   calibration display. Wire the Calibrate action to a single firmware
   start request. Keep display zeroing local. Remove duplicate application
   of firmware offsets (do not remove unrelated unit conversions).
4. Hook up non-blocking GUI status and timeout/reconnect behavior. Preserve
   log/database formats and existing recorded data. Changes to other
   analysis functionality are out of scope.
5. Use the following acceptance cases before handoff. Record which cases
   were simulated and which were confirmed on actual hardware.

| Acceptance test | Expected behavior |
|-----------------|-------------------|
| Auth fragmented, final `OK\n` coalesced with binary bytes | v3 proof succeeds and all remaining binary bytes are delivered to parser |
| Split headers/lengths/CRC, mixed frames in one read, noise, invalid CRC or oversized length | Complete valid frames emitted in order; corrupt frames rejected; incomplete tails retained |
| Info with/without detail bit | New controller or legacy fallback selected; auth stays v3 |
| Known command and status vectors | Exact bytes and decoded fields match the assertions above |
| ACK, progress, early/lost completion event | One start; success only after matching idle terminal result |
| Stale request ID and lost ACK / timeout | Ignore stale reply; poll again with new ID; no automatic repeat start |
| Duplicate start or active device session | Correct busy/session error; no new operation during busy state |
| New calibration passes on stationary standalone device | Stored settings and measured quality read back; graph resumes |
| Movement, insufficient reads, simulated storage failure | Report failure; preserve previous active offsets/quality and old recordings |
| Disconnect during operation; reconnect; power cycle | Re-authenticate and refresh status; no unsupported claim about prior attempt; stored quality recovered after successful save |
| Local graph zero and ordinary telemetry | No calibration command for display zero; no double correction; existing units retained |

Run the firmware repository's existing host tests from its root:

```text
python -m unittest discover -s test -q
```

See [test/test_stasys_packet.py](../test/test_stasys_packet.py),
[test/test_host_proto_helper.py](../test/test_host_proto_helper.py) and
[test/test_stasys_cal.py](../test/test_stasys_cal.py). In the desktop
repository, add equivalent transport/controller tests using a fake serial
connection and the vectors above. Then perform stationary standalone-board
validation following [hardware-validation.md](hardware-validation.md).
Host tests and documentation examples do not prove physical sensor accuracy
or successful integration with an untested desktop application.

An implementation report should list changed client files, which protocol
paths were adapted, how local display zero differs from device calibration,
test results, and any remaining hardware/client checks.

## Failure handling

| Situation | Firmware behaviour | What the client sees |
|-----------|--------------------|-----------------------|
| Wrong proof, attempt 1 or 2 | Stays connected, nonce unchanged | `FAIL\n`, may retry with the same nonce |
| Wrong proof, attempt 3 | Disconnects | Connection closes — no `FAIL\n` is sent |
| `PROOF` line malformed, too short, too long, or not hex | Counts as a failed attempt | `FAIL\n` (or disconnect on attempt 3) |
| No `PROOF` within 10 s of connection open | Disconnects when the deadline is checked | Connection closes |
| Second concurrent connection | The new connection is dropped | Connection closes immediately |

Notes:

- The firmware checks the 10 s deadline on input and from the TX task.
  A silent connection also expires.
- The `FAIL` line does not repeat the challenge. Retry with the same nonce, or
  reconnect to get a fresh one.
- Send exactly 64 hex digits after the `PROOF ` prefix. Trailing data fails the attempt.
- Hex is case-insensitive on input — `proof.hex()` (lowercase) is fine.
- A `PROOF` line longer than 160 characters fails the attempt.

## Pitfalls

- **Use the MAC bytes verbatim.** The 6 bytes from the `AUTH` line are the
  identity. Re-parsing them from a formatted string (`AA:BB:CC:DD:EE:FF`)
  risks a different byte order and a rejected proof.
- **Stop reading text after `OK\n`.** Binary frames follow immediately, and a
  `0x0A` byte inside a float payload will look like a line break to a naive
  line reader. Switch to the binary parser at `OK\n`, and keep any bytes that
  arrived in the same read.
- **The nonce is single-use and per-connection.** Never cache a proof or reuse
  a nonce across connections.
- **The salt must match the firmware exactly.** A mismatch produces a valid-
  looking proof that the device rejects with `FAIL`.
- **The firmware sends `READY v=3` once**, at connection open. Do not wait for
  a repeated broadcast.
- **Float32 fields lose precision.** The firmware serializes IEEE-754
  float32, so a value of `0.1` reads back as `0.10000000149011612`. Compare
  with a tolerance (`math.isclose`) rather than `==`.

## Release considerations

The SPP service does not require encryption or check the peer's bond.
The public test fixture is for development. See the
[release considerations](STASYS_AUTH_PROTOCOL.md#11-release-considerations).
