# STASYS Bluetooth Protocol v3 — Android Integration and Calibration Guide

**Last updated:** 2026-12-26

STASYS requires a v3 proof before it streams. The SPP service uses
`ESP_SPP_SEC_NONE`. The firmware does not require link encryption or check
for an existing bond. The host can impose its own pairing policy.

**Audience:** Android / Flutter developers building the companion app.
**Wire spec canonical source:** `src/spp_link.cpp` (handshake) and
`components/app_protocol/app_protocol.cpp` (crypto).

Python counterpart: [STASYS_AUTH_PROTOCOL_PYTHON.md](STASYS_AUTH_PROTOCOL_PYTHON.md).
Both describe the same authentication and frame format. For the new calibration workflow, use [section 7](#7-android-sensor-calibration).

> **Breaking change vs. older docs.** The current firmware **always** greets
> with `READY v=3\n` and **always** requires a valid `PROOF`. There is no
> `READY v=2` path and no unauthenticated telemetry. If you are still coding
> against the old "v2 streams immediately" behaviour, update the client.
>
> After `OK\n` the link carries **more than one frame type** (see
> [After OK: stream contents](#6-after-ok-stream-contents)). A parser that only
> resynchronises on `AA BB` will fall out of sync.

---

## 1. Connection sequence

```text
Android                                STASYS
   |  RFCOMM connect                    |
   |  Pair if the host requests it      |
   |----------------------------------->|
   |                                    |
   |  "READY v=3\n"                     |
   |<-----------------------------------|
   |  "AUTH <64-hex-nonce> <12-hex-mac>\n"
   |<-----------------------------------|
   |                                    |
   |  "PROOF <64-hex-hmac>\n"           |
   |----------------------------------->|
   |                                    | verify (constant time)
   |  "OK\n"                            |
   |<-----------------------------------|
   |                                    |
   |  binary frames (AA BB / AA CC /    |
   |  AA 55) from this byte onward      |
   |<==================================>|
```

`READY v=3` and `AUTH …` are written back-to-back on connect. Treat the link as
one continuous byte stream: the second line may arrive in the same SPP read as
the first.

### Pairing

Use Android's system pairing flow when prompted. This firmware uses
**Just Works**, auto-confirms the SSP request and rejects legacy PIN pairing.

Only **one** active SPP connection is allowed. A second connection is
disconnected immediately.

---

## 2. Handshake line grammar

Every line ends with `\n`. A `\r` is ignored, so both `\n` and `\r\n` work.
All hex is case-insensitive on input; the firmware emits lowercase.

| Direction | Line | Regex | Meaning |
|-----------|------|-------|---------|
| FW → App | `READY v=3` | `^READY v=(\d+)$` | Protocol version. Sent once per connection. |
| FW → App | `AUTH <nonce> <mac>` | `^AUTH ([0-9a-fA-F]{64}) ([0-9a-fA-F]{12})$` | Challenge |
| App → FW | `PROOF <hmac>` | `^PROOF [0-9a-fA-F]{64}\n$` | Response |
| FW → App | `OK` | `^OK$` | Authenticated — stream begins |
| FW → App | `FAIL` | `^FAIL$` | Bad proof; retry with the **same** nonce |

| Parameter | Size | Notes |
|-----------|------|-------|
| Nonce | 32 bytes → 64 hex | Fresh per connection (`esp_fill_random`) |
| MAC / identity | 6 bytes → 12 hex | `ESP_MAC_BT`; use these bytes **verbatim** |
| Proof | 32 bytes → 64 hex | HMAC-SHA-256 output |
| Handshake timeout | 10 s | Checked on input and by the TX task, including silent connections |
| Max attempts | 3 | 3rd failure disconnects without sending `FAIL` |
| Max line length | 160 chars | A longer `PROOF` line fails the attempt |

---

## 3. Constants

The firmware's dev salt is published in `src/spp_link.cpp`:

```c
static const uint8_t STASYS_AUTH_SALT[32] = {
    0x00, 0x01, ..., 0x1f   // bytes(range(32)) — development only
};
```

| Name | Value |
|------|-------|
| Auth domain | `"STASYS-AUTH/v3"` (14 ASCII bytes, **no NUL**) |
| Nonce size | 32 |
| MAC size | 6 |
| Transcript size | 52 (`14 + 6 + 32`) |
| Proof size | 32 |
| Telemetry frame | 36 bytes (`AA BB`) |
| Shot event frame | 31 bytes (`AA CC`) |
| Framed protocol | `AA 55`, CRC-16/CCITT |

For development, the app and firmware must use the same 32-byte test salt.
If they differ, the device replies `FAIL` even though the proof looks valid.

---

## 4. Key derivation and proof

```text
device_key = HMAC-SHA-256(key = SALT[32], message = BT_MAC[6])
transcript = "STASYS-AUTH/v3" || BT_MAC[6] || NONCE[32]      // 52 bytes
proof      = HMAC-SHA-256(key = device_key, message = transcript)
```

`BT_MAC` is the 6 bytes from the `AUTH` line — **not** a re-formatted string
from the Android Bluetooth API or your UI.

### Dart / Flutter (`package:crypto`)

```dart
import 'dart:convert';
import 'dart:typed_data';
import 'package:crypto/crypto.dart';

const _domain = 'STASYS-AUTH/v3';

Uint8List deriveDeviceKey(List<int> salt, List<int> mac) =>
    Uint8List.fromList(Hmac(sha256, salt).convert(mac).bytes);

Uint8List buildTranscript(List<int> mac, List<int> nonce) =>
    Uint8List.fromList([...utf8.encode(_domain), ...mac, ...nonce]);

Uint8List computeProof(List<int> salt, List<int> mac, List<int> nonce) {
  final deviceKey = deriveDeviceKey(salt, mac);
  return Uint8List.fromList(
    Hmac(sha256, deviceKey).convert(buildTranscript(mac, nonce)).bytes,
  );
}

String toHex(List<int> bytes) =>
    bytes.map((b) => b.toRadixString(16).padLeft(2, '0')).join();

List<int> fromHex(String hex) => [
      for (var i = 0; i < hex.length; i += 2)
        int.parse(hex.substring(i, i + 2), radix: 16),
    ];
```

### Kotlin (native Android)

```kotlin
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

private fun hmacSha256(key: ByteArray, msg: ByteArray): ByteArray =
    Mac.getInstance("HmacSHA256").apply {
        init(SecretKeySpec(key, "HmacSHA256"))
    }.doFinal(msg)

fun deriveDeviceKey(salt: ByteArray, mac: ByteArray): ByteArray =
    hmacSha256(salt, mac)

fun computeProof(salt: ByteArray, mac: ByteArray, nonce: ByteArray): ByteArray {
    val transcript = "STASYS-AUTH/v3".toByteArray(Charsets.US_ASCII) + mac + nonce
    return hmacSha256(deriveDeviceKey(salt, mac), transcript)
}
```

---

## 5. Reference state machine

Sketch for `flutter_bluetooth_serial` (`connection.input!.listen(...)`).
Key point: while authenticating, split the byte stream on `\n`; once `OK`
arrives, hand **every remaining byte from that same chunk** to the binary
parser.

```dart
import 'dart:convert';
import 'dart:typed_data';

class StasysHandshake {
  StasysHandshake({
    required this.salt, required this.write,
    required this.onReady, required this.onRest,
  });

  final List<int> salt;                 // must match firmware
  final void Function(List<int> bytes) write;
  final void Function() onReady;
  final void Function(List<int> bytes) onRest; // binary parser
  bool _binary = false;

  final List<int> _text = [];
  bool _gotReady = false;
  List<int>? _mac;
  List<int>? _nonce;
  int _attempts = 0;

  void feed(Uint8List chunk) {
    if (_binary) {
      onRest(chunk);
      return;
    }
    var start = 0;
    for (var i = 0; i < chunk.length; i++) {
      if (chunk[i] != 0x0A) continue;           // '\n'
      _text.addAll(chunk.sublist(start, i));
      final line = latin1.decode(_text).trimRight();
      _text.clear();
      start = i + 1;

      if (_handleLine(line)) {                  // returns true on OK
        _binary = true;
        onReady();
        final rest = chunk.sublist(start);
        if (rest.isNotEmpty) onRest(rest);      // feed binary parser
        return;
      }
    }
    _text.addAll(chunk.sublist(start));         // partial line, keep
  }

  bool _handleLine(String line) {
    if (!_gotReady) {
      if (line != 'READY v=3') throw StateError('unsupported greeting: $line');
      _gotReady = true;
      return false;
    }
    if (_nonce == null) {
      final m = RegExp(r'^AUTH ([0-9a-fA-F]{64}) ([0-9a-fA-F]{12})$').firstMatch(line);
      if (m == null) throw StateError('expected AUTH');
      _nonce = fromHex(m.group(1)!);
      _mac = fromHex(m.group(2)!);
      _sendProof();
      return false;
    }
    if (line == 'OK') return true;
    if (line == 'FAIL') {
      _attempts++;
      if (_attempts >= 3) throw StateError('auth failed 3 times; reconnect');
      _sendProof();                             // same nonce
      return false;
    }
    throw StateError('unexpected line: $line');
  }

  void _sendProof() {
    final proof = computeProof(salt, _mac!, _nonce!);
    write(utf8.encode('PROOF ${toHex(proof)}\n'));
  }
}
```

Use one subscription for the lifetime of the socket. Route every chunk to
`feed`. The required `onRest` handler receives the tail after `OK` and later
binary chunks. Handle socket closure through the subscription's `onDone` and
`onError` handlers. Start a new handshake object after reconnecting.

The TX task checks the 10 s deadline on its normal 10 ms cycle. Keep a
client watchdog as a fallback for a stalled socket.

---

## 6. After OK: stream contents

The post-auth byte stream is **multiplexed**. Distinguish frames by the byte
after `0xAA`:

| Bytes 0..1 | Frame | Length | When |
|------------|-------|--------|------|
| `AA BB` | Telemetry | 36 B fixed | ~100 Hz after auth, paused during quick calibration |
| `AA CC` | Shot event | 31 B fixed | Each detected shot |
| `AA 55` | Framed protocol | `7 + len` | Responses to app commands; session/shot/analytics events |

`AA 55` only appears after the app sends a framed command (or after
`START_SESSION`, for framed shot events). If the app never uses the framed
protocol, the stream is only `AA BB` + `AA CC`.

Parser rules:

1. Scan forward to `0xAA`; if the next byte is not `BB`, `CC`, or `55`,
   advance one byte and rescan.
2. Validate each frame's checksum before emitting it.
3. On a checksum failure, advance **one byte** (not the whole frame) and
   rescan — a corrupt frame can contain a false header.
4. Keep any incomplete tail in the buffer for the next SPP read.

### 6.1 Telemetry frame — `AA BB` (36 bytes)

| Bytes | Field |
|-------|-------|
| 0..1 | `0xAA 0xBB` |
| 2..25 | six `float32` little-endian: `ax, ay, az` (m/s²), `gx, gy, gz` (rad/s) |
| 26..31 | three `int16`: `mag_x, mag_y, mag_z` (raw counts) |
| 32..33 | `uint16` little-endian: piezo (raw ADC) |
| 34 | `uint8`: battery percent |
| 35 | XOR of bytes 2..34 |

### 6.2 Shot event — `AA CC` (31 bytes)

| Bytes | Field |
|-------|-------|
| 0..1 | `0xAA 0xCC` |
| 2..5 | `uint32` `timestamp_us` |
| 6..7 | `uint16` `shot_number` |
| 8..9 | `uint16` `piezo_peak` |
| 10..21 | six `int16`: accel peak x/y/z, gyro peak x/y/z |
| 22..27 | three `int16`: mag x/y/z at shot epoch (calibrated offset if set) |
| 28 | `int8` `recoil_axis` (0=X, 1=Y, 2=Z) |
| 29 | `int8` `recoil_sign` (+1/−1) |
| 30 | XOR of bytes 2..29 |

### 6.3 Framed protocol — `AA 55`

```text
[AA 55] [type:1] [len:2 LE] [payload:len] [crc16:2 LE]
crc16 = CRC-16/CCITT-FALSE over (type || len_lo || len_hi || payload)
        polynomial 0x1021, init 0xffff, no reflection, no final XOR
len    <= 64
```

Common types: commands `0x01–0x05`, `0x23–0x28`; events `0x10–0x15`;
responses `0x80–0x86`. Reference implementation:
[`tools/stasys_proto.py`](../tools/stasys_proto.py). Send `data_mode = 2` via
`SET_CONFIG` if you want the legacy `AA BB`/`AA CC` streams disabled and only
use the framed protocol.

> **Do not** switch to line-oriented reading after `OK`. A `0x0A` byte inside
> a float payload looks like a newline to a naive text reader.

---

## 7. Android sensor calibration

### 7.1 What the Calibrate button does

Firmware release field `0x00010002` introduces quick calibration. The
authentication protocol remains v3. Quick calibration measures the stationary
gyroscope offset and saves it on the ESP32. It runs in any stationary
orientation. Accelerometer readings are used to check stillness. Existing
accelerometer calibration, magnetometer offsets, temperature coefficient and
mount mode are preserved.

- **Firmware** owns sensor acquisition, validation, flash storage and bias
  correction. The application receives corrected telemetry.
- **Application** owns the instructions, progress, errors, connection state and
  optional display zeroing. Do not subtract the firmware's stored offsets
  again. A display reset must never send `CALIBRATE_START`.
- **Factory calibration** may provide accelerometer offsets from known
  reference orientations. A factory setup routine is outside this release.
  The saved `factory_calibrated` flag is preserved; it is not set by quick
  calibration.
- **Magnetometer** offsets are separate. Quick calibration neither measures
  nor changes them. The existing advanced `SET_MAG_OFFSET` command stores
  supplied offsets. This release does not implement a magnetic calibration
  wizard, magnetic field quality score, or temperature compensation.

Use a stationary device on a stable surface. No particular face needs to point
up. Quick calibration is intended to take about 3.5 seconds plus sensor/flash
overhead (500 ms settling, up to 300 samples with 10 ms delays, then validation
and storage). Actual duration and limits must be validated on the board.
Motion, insufficient successful reads or a storage error causes a failed
attempt. No candidate offsets are saved after motion or read failure. On a
storage error the last active RAM settings remain in use. Following a power
interruption or flash error, re-query the device after restarting.

The reported 1–100 quality value describes stationary sample consistency.
It is not an accuracy percentage or a complete calibration of every sensor.

### 7.2 Discover capabilities after authentication

After `OK\n`, send `GET_INFO` (`0x03`, empty payload). Its `RSP_INFO`
(`0x81`) payload is 14 bytes:

| Offset | Type | Meaning |
|--------|------|---------|
| 0–3 | uint32 LE | Firmware version (this release `0x00010002`) |
| 4 | uint8 | Hardware rev |
| 5–8 | uint32 LE | Build timestamp |
| 9–10 | uint16 LE | Supported features |
| 11 | uint8 | IMU WHOAMI |
| 12–13 | bytes | Reserved |

Feature `0x0400` indicates the new calibration detail query is supported.
Feature `0x0080` indicates that an existing calibration is active, not that
quick calibration has run during the current connection. Test feature bits,
instead of matching the entire feature word. The legacy status query is
available even when `0x0400` is absent.

### 7.3 Commands and responses

All entries use the normal `AA 55` binary framing after authentication. All
multi-byte integers are little-endian; the length excludes the header and CRC.

| Direction | Type | Payload | Meaning |
|-----------|------|---------|---------|
| App → FW | `0x23 CALIBRATE_START` | Empty | Request one quick calibration |
| App → FW | `0x24 CALIBRATE_STATUS` | Empty | Request legacy status |
| App → FW | `0x26 GET_CALIBRATION` | Empty | Read saved sensor parameters |
| App → FW | `0x28 CAL_DETAIL` | 4 B, uint32 request ID | Request current detailed state |
| FW → App | `0x83 RSP_ACK` | 2 B | Command accepted |
| FW → App | `0x84 RSP_CAL_STATUS` | 3 B | Legacy status |
| FW → App | `0x14 EVT_CALIBRATION_DONE` | 2 B | Legacy completion notification |
| FW → App | `0x85 RSP_CALIBRATION` | 23 B | Stored calibration parameters |
| FW → App | `0x86 RSP_CAL_DETAIL` | 13 B | Detailed state and echoed request ID |
| FW → App | `0x80 RSP_ERROR` | 33 B | Error code and message |

`RSP_ACK` bytes are `command_id, status` (both unsigned). For a successful
start request they are `23 00`. This confirms that the job was queued;
it does not confirm successful calibration. Neither status query sends an
additional ACK.

#### Detailed status (0x86)

This is the preferred source of truth for the new Android app. Poll it
throughout the operation, even if the completion notification is received.

| Offset | Type | Field | Meaning |
|--------|------|-------|---------|
| 0 | uint8 | phase | 0 idle, 1 settling, 2 sampling, 3 validating, 4 saving |
| 1 | uint8 | progress | 0–100, firmware-reported progress; 100 on success |
| 2 | uint8 | result | 0 none yet, 1 success, 2 motion/invalid stationary reading, 3 insufficient sensor reads, 4 storage error |
| 3 | uint8 | saved_quality | 0 unknown; 1–100 quality of last successful quick calibration |
| 4 | uint8 | is_calibrated | 1 when an existing calibration is active, otherwise 0 |
| 5–8 | uint32 LE | attempt_id | Increments on accepted start, resets on reboot |
| 9–12 | uint32 LE | request_id | Exact request ID from the `0x28` query |

A nonzero phase means the operation is still running. Only show success for
the active attempt when phase=0 and result=1. A failure can leave
`is_calibrated=1` and the previous `saved_quality` intact. The latest
attempt result and the stored calibration are distinct.

Choose a fresh unsigned 32-bit request ID for each poll (e.g. increment a
counter seeded with a random value on app startup). Do not reuse an ID while
its response could still be in flight. Ignore responses with a different
request ID. A calibration attempt ID is device-local and boot-local. It is
not an ID for a persistent recording.

#### Legacy compatibility (0x84 and 0x14)

The legacy packet lengths and order have not changed.

- `0x84` bytes are `quality, is_calibrated, in_progress`. Quality is zero
  while busy, after a failed attempt, or when no measured quick calibration
  quality is known. If available, successful quality is restored after
  reboot. The previous fabricated fallback value of 80 has been removed.
- `0x14` bytes are `quality, is_calibrated`. Quality zero means the
  attempt failed on this firmware; nonzero means it passed. A previously
  valid record can still give `is_calibrated=1` after failure.
- Both frames may be delayed or lost if the link is congested or disconnected.
  The completion event can be queued just before the worker returns to idle.
  Always confirm idle using a status query. Older firmware without feature
  `0x0400` does not provide detailed reasons, attempt IDs or genuine progress.
  Display indeterminate progress for that firmware.

#### Saved parameters (0x85)

The existing 23-byte packed layout remains unchanged.

| Offsets | Fields | Representation |
|---------|--------|----------------|
| 0–5 | accel_bias_x/y/z | three int16 LE, native IMU counts |
| 6–11 | gyro_bias_x/y/z | three int16 LE, native IMU counts |
| 12–17 | mag_offset_x/y/z | three int16 LE, magnetic counts |
| 18–19 | temp_coeff | int16 LE, reserved |
| 20 | mount_mode | uint8, 0–6 |
| 21 | is_calibrated | uint8, saved user-calibration flag |
| 22 | factory_calibrated | uint8, saved factory flag |

In status messages, the active flag is the OR of the two stored flags.
These parameters are useful for diagnostics and readback. Never treat them
as additional offsets to subtract from telemetry. The existing axis convention
is unchanged: mount mode transforms the accelerometer only, and magnetic
values retain their sensor axes.

#### Rejected requests and failure messages

The first byte of `0x80` is the error code; the next 32 bytes are a
NUL-terminated message. Error frames have no command ID. Serialize state-changing
requests so a reply can be associated with the outstanding operation.

| Code | When | Suggested app text |
|------|------|--------------------|
| `0x01` | Invalid detail request length | Check app protocol |
| `0x02` | Session active; calibration/configuration change rejected | Stop the current recording before calibrating |
| `0x0b` | Calibration busy; duplicate start, recording start or calibration setting change rejected | Calibration is already in progress |
| `0x0e` | Calibration worker or IMU unavailable | Sensor unavailable; reconnect or restart the device |

Asynchronous errors are reported in detailed status `result`, not by an
additional `RSP_ERROR`:

| Result | Suggested app text |
|--------|--------------------|
| 2 | Device moved or readings were unstable. Place the sensor on a stable surface and try again. |
| 3 | Insufficient sensor data. Check the device and try again. |
| 4 | Calibration could not be saved. The active settings were retained. |
| 1 | Quick calibration successful. |

### 7.4 Recommended app workflow

```mermaid
sequenceDiagram
    participant U as User
    participant A as Android
    participant F as Firmware
    A->>F: GET_INFO
    F-->>A: RSP_INFO
    A->>F: CAL_DETAIL (request ID)
    F-->>A: Current saved status
    U->>A: Start calibration
    A->>F: CALIBRATE_START
    F-->>A: ACK
    loop Until idle
        A->>F: CAL_DETAIL (fresh request ID)
        F-->>A: Phase, progress, result
        A-->>U: Show measured progress
    end
    F-->>A: Completion event may arrive during polling
    A->>F: GET_CALIBRATION (optional)
    F-->>A: Stored parameters
    A-->>U: Success or specific failure
```

1. On connection, authenticate and read capabilities and current calibration
   state. If no calibration is active, prompt first-time setup. If active
   but saved quality is unknown, offer quick calibration without displaying a
   fabricated quality. If already busy, show its progress and do not start again.
2. Ensure recording is stopped on both app and device. Explicitly finish a
   firmware session with `STOP_SESSION` (`0x02`); if an old session is still
   active after reconnect, stop it before starting calibration.
3. Show the instructions and an explicit Start calibration button. Read the
   latest detail snapshot, remember its attempt ID and send `0x23` once.
4. Treat the ACK as acceptance only. Poll every 250–500 ms, at most one
   outstanding status query at a time. Check the echoed request ID and expect
   the attempt ID to advance for an accepted start (uint32 arithmetic).
5. Disable new recordings, repeated calibration and advanced calibration
   settings while busy. Pause plotting and mark the graph gap. The firmware
   pauses new normal telemetry during calibration; an in-flight frame can
   still arrive. Keep the socket reader, parser and status polling active.
6. After a matching idle result, show the outcome. Restore graph updates.
   Offer manual retry on failure. Keep the old calibration if it is active.
   If no old calibration is active, leave the first-time calibration prompt
   visible. Never delete old app session data on calibration failure.
7. On no response, expire the outstanding request ID and issue a new status
   query. After 15 seconds show a delayed/unconfirmed state and continue
   querying if the socket works; do not automatically resend start or
   assume the operation failed. Actual hardware may take longer.
8. On socket closure, mark the pending result unconfirmed. The ESP32 continues
   calibration independently of Bluetooth. After re-authentication read a
   fresh detailed state (use a new request ID). Resume progress if busy,
   show a confirmed outcome only when the attempt can be identified, and
   otherwise show the current saved state. A device reboot resets the attempt
   ID and result. A saved record can still be restored.

An app with the older protocol can poll `0x24` and check the `0x14` event.
If it cannot confirm which attempt completed after a timeout/disconnection,
show current calibration status and an unconfirmed result instead of guessing.

### 7.5 Kotlin integration snippets

Use these helpers with the existing RFCOMM connection and mixed-frame parser.
Call `readCalDetail` only after verifying the frame type, length and CRC. Send
binary frames via the same serialized socket writer used by other commands.

```kotlin
import java.nio.ByteBuffer
import java.nio.ByteOrder

private fun crc16(data: ByteArray): Int {
    var crc = 0xffff
    for (b in data) {
        crc = crc xor ((b.toInt() and 0xff) shl 8)
        repeat(8) {
            crc = if ((crc and 0x8000) != 0)
                ((crc shl 1) xor 0x1021) and 0xffff
            else (crc shl 1) and 0xffff
        }
    }
    return crc
}

fun commandFrame(type: Int, payload: ByteArray = byteArrayOf()): ByteArray {
    require(type in 0..255 && payload.size <= 64)
    val body = byteArrayOf(type.toByte(), payload.size.toByte(), 0) + payload
    val crc = crc16(body)
    return byteArrayOf(0xaa.toByte(), 0x55) + body +
        byteArrayOf(crc.toByte(), (crc ushr 8).toByte())
}

val startCalibration = commandFrame(0x23)
fun requestCalDetail(requestId: Long): ByteArray {
    require(requestId in 0..0xffffffffL)
    val payload = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
        .putInt(requestId.toInt()).array()
    return commandFrame(0x28, payload)
}

data class CalDetail(
    val phase: Int, val progress: Int, val result: Int,
    val savedQuality: Int, val calibrated: Boolean,
    val attemptId: Long, val requestId: Long
)

fun readCalDetail(payload: ByteArray): CalDetail {
    require(payload.size == 13)
    val b = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
    fun u8() = b.get().toInt() and 0xff
    fun u32() = b.int.toLong() and 0xffffffffL
    return CalDetail(u8(), u8(), u8(), u8(), u8() != 0, u32(), u32())
}
```

In Flutter, the same fields are available via `ByteData.getUint8` and
`getUint32(offset, Endian.little)`; use offsets 5 and 9 for attempt and
request IDs. See the existing Dart handshake and shared framing rules above.

Use a single connection state holder (e.g. ViewModel or Flutter controller).
Do not put the calibration operation itself in a disposable screen widget.
Cancel only the app's polling timers when the screen/connection is disposed;
closing the screen does not cancel the device job.

### 7.6 Binary test vectors

These are complete frames including the CRC. The detail response example
represents a successful attempt 1, with quality 100, replying to request
`0x12345678`. Actual readings and IDs vary.

```text
GET_INFO     = aa 55 03 00 00 cc 95
START        = aa 55 23 00 00 0a 13
STATUS       = aa 55 24 00 00 9a 96
DETAIL       = aa 55 28 04 00 78 56 34 12 ce da
ACK          = aa 55 83 02 00 23 00 d3 63
DONE         = aa 55 14 02 00 64 01 f7 a6
DETAIL_REPLY = aa 55 86 0d 00 00 64 01 64 01 01 00 00 00 78 56 34 12 9e 4c
READBACK     = aa 55 26 00 00 fa f8
```

### 7.7 Storage and migration

The firmware reads the new complete record from NVS namespace `calib`, key
`record_v1`. If absent, it reads the old individual keys. Old offsets and
flags are retained, with quick calibration quality unknown. A successful
quick calibration or an explicit mount/mag change writes the new single
record. The original legacy keys are left in place. A downgrade to older
firmware may therefore restore its earlier settings. No flash erase is
required for migration. Stored quality survives reboot; attempt ID and result
do not. A full NVS erase removes calibration.

First-generation accelerometer offsets may have been generated under the old
flat-orientation assumption. Quick calibration preserves them, including
legacy offsets, and does not validate them. Treat factory accelerometer
verification as separate work.

### 7.8 Android acceptance checklist (standalone stationary device)

- Authentication and existing frame parsing continue to work, including
  mixed frame types and fragmented reads.
- A successful quick calibration restores the gyroscope offset and saves
  measured quality. Verify stored records after power cycling.
- A failed attempt with movement or invalid readings keeps existing
  offsets and flags. On a new device with no valid record, failure leaves
  calibration inactive.
- Verify the same stationary procedure when the device is resting on
  different faces. The accelerometer offsets and magnetometer offsets
  must not change.
- Start twice; check the busy error. Start a session while calibrating and
  attempt calibration during an active session; check both rejections.
- Disconnect during calibration and reconnect. Poll until idle. Reboot
  and verify the stored record without claiming a new success.
- Simulate lost completion notifications or delayed status responses.
  Confirm the app uses request IDs and does not resend calibration
  automatically or show stale progress.
- Verify advanced magnetic and mount settings remain separate, and
  graph zeroing never modifies flash.

Host tests cover the protocol, acceptance/rejection paths and simulated
persistence errors. They do not establish physical sensor accuracy.
Perform the target build and board validation before deployment.

---

## 8. Failure handling

| Situation | Firmware behaviour | What the app sees |
|-----------|--------------------|-------------------|
| Wrong proof, attempts 1–2 | Stays connected; nonce unchanged | `FAIL\n`; retry with same nonce |
| Wrong proof, attempt 3 | Disconnects first | Socket closes; **no** `FAIL` |
| `PROOF` malformed / short / non-hex | Counts as failed attempt | `FAIL\n` or close on 3rd |
| `PROOF` line > 160 chars | Counts as failed attempt immediately | `FAIL\n` or close on 3rd |
| No `PROOF` within 10 s | Requests a disconnect even without input | Socket closes |
| Second concurrent connection | New connection dropped | Immediate close |
| Synchronous handshake or legacy write failure | Resets the link and requests a disconnect | Socket closes |
| Synchronous framed write failure | Attempts to put the frame back at the front of the TX queue | A response may be delayed |
| `READY` other than `v=3` | — | App should refuse to continue |

Retry policy: on `FAIL`, resend `PROOF` (attempts 1–2) with the **same nonce**.
On disconnect, close the socket, reconnect, and use the fresh `AUTH` line.

---

## 9. Development test vector

```text
SALT       = 00 01 02 ... 1f  (32 bytes)
BT_MAC     = aa bb cc dd ee ff
nonce      = 00 01 02 ... 1f  (32 bytes)
transcript = 5354415359532d415554482f7633aabbccddeeff000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f
device_key = 9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f
proof      = ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9
```

Dart self-test (run it before touching hardware):

```dart
void main() {
  final salt = List<int>.generate(32, (i) => i);
  final mac = [0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff];
  final nonce = List<int>.generate(32, (i) => i);

  final key = deriveDeviceKey(salt, mac);
  final proof = computeProof(salt, mac, nonce);

  assert(toHex(key) ==
      '9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f');
  assert(toHex(proof) ==
      'ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9');
}
```

---

## 10. Manual test on device

1. Pair the phone with `STASYS-XXXX` (Just Works, no PIN).
2. Open the SPP socket (UUID `00001101-0000-1000-8000-00805F9B34FB`).
3. Log every line received until `OK`:
   ```text
   READY v=3
   AUTH <nonce> <mac>
   OK
   ```
4. After `OK`, dump the first bytes:
   ```text
   AA BB …   (telemetry, 36 B)
   AA CC …   (after a shot, 31 B)
   ```
5. Sanity checks:
   - Wrong salt → `FAIL` twice, then disconnect.
   - Sending a second `PROOF` after `OK` → bytes are treated as framed-protocol
     input, not auth. Don’t.
   - Disconnecting and reconnecting → new nonce each time.

Useful: capture with `adb logcat`, or replay the handshake in Python with
[`tools/stasys_packet.py`](../tools/stasys_packet.py) to isolate whether a
failure is app-side or device-side.

---

## 11. Pitfalls

- **Use the MAC bytes verbatim.** The 6 bytes on the `AUTH` line are the
  identity. Re-parsing from `AA:BB:CC:DD:EE:FF` risks reordered bytes and a
  rejected proof.
- **One PROOF only.** After `OK`, the auth reader is closed; further text goes
  into the framed decoder.
- **Nonce is single-use per connection.** Never cache a proof.
- **Same nonce after `FAIL`.** The device does not re-issue a challenge.
- **Deadline.** Complete the proof exchange within 10 seconds of connection.
  Retries share that same deadline.
- **Keep leftover bytes.** The `OK\n` line and the first `AA BB` frame can
  arrive in the same SPP read.
- **Mixed frames after `OK`.** Reset on `AA` and branch on the second byte.
- **Float32 precision.** `0.1` reads back as `0.10000000149…`; compare with a
  tolerance.
- **Pairing.** Follow the host pairing prompt. The firmware rejects legacy PIN requests.
- **Development builds.** The test fixture must match on both sides.

---

## 12. Release considerations

This build uses the public development fixture in `src/spp_link.cpp`. The
proof exchange gates the stream. It provides no payload encryption.
Provision protected device credentials and validate the intended Bluetooth
transport policy before production use.
