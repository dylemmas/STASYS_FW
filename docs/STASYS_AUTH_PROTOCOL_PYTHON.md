# STASYS Bluetooth Auth Protocol (v3) — Python Guide

App-layer HMAC challenge-response before binary sensor frames are sent.
Bluetooth SPP stays open (`ESP_SPP_SEC_NONE`); only authenticated clients get
telemetry.

This is the Python companion to [STASYS_AUTH_PROTOCOL.md](STASYS_AUTH_PROTOCOL.md),
which is the canonical wire spec. The Android guide lists Dart snippets; this one
lists Python. The two describe the same bytes.

**Post-auth binary parsing** (telemetry `AA BB` / `AA BC`, framed `AA 55`, shot timing): [STASYS_PARSING_GUIDE_PYTHON.md](STASYS_PARSING_GUIDE_PYTHON.md). Android twin: [STASYS_PARSING_GUIDE_ANDROID.md](STASYS_PARSING_GUIDE_ANDROID.md).

> **A working implementation already exists.** [tools/stasys_packet.py](../tools/stasys_packet.py)
> implements this entire protocol — handshake, transcript, proof, frame parsing —
> and is covered by [test/test_stasys_packet.py](../test/test_stasys_packet.py).
> Prefer importing it over writing your own; see
> [Using the bundled implementation](#using-the-bundled-implementation).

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

`tools/stasys_packet.py` already provides every piece. Import from the
repository root:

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
        raise RuntimeError(f"authentication failed: {result!r}")```

## Live COM-port usage

On Windows, use the **outgoing** Bluetooth COM port for the STASYS device. Do
not use the USB COM port used by PlatformIO for flashing and firmware logs.
Install the optional serial dependency:

```text
python -m pip install pyserial
```

Stream live packets as JSON:

```text
python tools/stasys_packet.py --port COM7
```

Stop after a fixed number of packets:

```text
python tools/stasys_packet.py --port COM7 --count 10
```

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

After `OK\n`, firmware sends 36-byte little-endian frames at 100 Hz.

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

Stream parsing: accumulate bytes; resync on `AA BB`; verify XOR; do not treat
each SPP read as one frame.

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

An arbitrary byte stream, with resynchronization on the `AA BB` header:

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

`SppReceiver` in `tools/stasys_packet.py` implements this state machine, and
rejects any greeting whose version is not `3`.

Older firmware that greets with `READY v=2\n` streams frames immediately and
has no `AUTH` line, so a client must skip steps 3–6 for it. The current
firmware always greets with `READY v=3\n` and always requires the proof — it
does not negotiate a lower version.

## Failure handling

| Situation | Firmware behaviour | What the client sees |
|-----------|--------------------|-----------------------|
| Wrong proof, attempt 1 or 2 | Stays connected, nonce unchanged | `FAIL\n`, may retry with the same nonce |
| Wrong proof, attempt 3 | Disconnects | Connection closes — no `FAIL\n` is sent |
| `PROOF` line malformed, too short, too long, or not hex | Counts as a failed attempt | `FAIL\n` (or disconnect on attempt 3) |
| No `PROOF` within 10 s of connection open | Disconnects when the deadline is checked | Connection closes |
| Second concurrent connection | The new connection is dropped | Connection closes immediately |

Notes:

- The 10 s deadline is evaluated when a `PROOF` line arrives, not on a timer
  tick. A client that sends nothing is not disconnected until it sends.
- The `FAIL` line does not repeat the challenge. Retry with the same nonce, or
  reconnect to get a fresh one.
- A `PROOF` line may carry trailing characters after the 64 hex digits; the
  firmware decodes only the first 64 and ignores the rest.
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

## Security notes

- Stops casual pairing and passive sniffing without the shared salt.
- Active MITM can still relay the handshake; stronger models need SSP numeric
  comparison (out of scope).
- Rotate the salt per product batch in firmware and app together.
- The development salt is `bytes(range(32))`. It is published in the firmware
  source and in the Android client — replace it before shipping.
