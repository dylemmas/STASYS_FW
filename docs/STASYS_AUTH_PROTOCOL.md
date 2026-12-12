# STASYS Bluetooth Protocol v3 — Android Integration Guide

Application-layer HMAC-SHA-256 challenge-response performed **before** the
firmware sends any sensor data. Bluetooth SPP itself stays unencrypted
(`ESP_SPP_SEC_NONE`); authentication is what gates telemetry.

**Audience:** Android / Flutter developers building the companion app.
**Wire spec canonical source:** `src/main.cpp` (handshake) and
`components/app_protocol/app_protocol.cpp` (crypto).

Python counterpart: [STASYS_AUTH_PROTOCOL_PYTHON.md](STASYS_AUTH_PROTOCOL_PYTHON.md).
Both describe the same bytes.

> **Breaking change vs. older docs.** The current firmware **always** greets
> with `READY v=3\n` and **always** requires a valid `PROOF`. There is no
> `READY v=2` path and no unauthenticated telemetry. If you are still coding
> against the old "v2 streams immediately" behaviour, update the client.
>
> After `OK\n` the link carries **more than one frame type** (see
> [After OK: stream contents](#after-ok-stream-contents)). A parser that only
> resynchronises on `AA BB` will fall out of sync.

---

## 1. Connection sequence

```text
Android                                STASYS
   |  RFCOMM connect (device must be    |
   |  bonded; Just Works pairing)       |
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

SPP on Android normally requires the peer to be bonded first
(`createRfcommSocketToServiceRecord`). The firmware uses **Just Works** IO
capability: it auto-accepts the SSP numeric-comparison confirmation and
**rejects legacy PIN pairing**. Android will show a system pairing prompt; the
user does not enter a PIN. Do not attempt to pass a PIN programmatically.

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
| Handshake timeout | 10 s | Checked when a line arrives, not on a timer |
| Max attempts | 3 | 3rd failure disconnects without sending `FAIL` |
| Max line length | 160 chars | A longer `PROOF` line fails the attempt |

---

## 3. Constants

The firmware's dev salt is published in `src/main.cpp`:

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

The app must ship the **same** 32-byte salt as the firmware build it targets.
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
  StasysHandshake({required this.salt, required this.write, required this.onReady});

  final List<int> salt;                 // must match firmware
  final void Function(List<int> bytes) write;
  final void Function() onReady;        // switch to binary parser

  final List<int> _text = [];
  bool _gotReady = false;
  List<int>? _mac;
  List<int>? _nonce;
  int _attempts = 0;

  void feed(Uint8List chunk) {
    var start = 0;
    for (var i = 0; i < chunk.length; i++) {
      if (chunk[i] != 0x0A) continue;           // '\n'
      _text.addAll(chunk.sublist(start, i));
      final line = latin1.decode(_text).trimRight();
      _text.clear();
      start = i + 1;

      if (_handleLine(line)) {                  // returns true on OK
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

  void Function(List<int> bytes) onRest = (_) {};
}
```

Client-side watchdog: the device only checks its 10 s deadline **when a line
arrives**. If no `PROOF` is ever sent, Android will not be disconnected until
it does. Add your own timer (≈12 s) and drop the socket.

---

## 6. After OK: stream contents

The post-auth byte stream is **multiplexed**. Distinguish frames by the byte
after `0xAA`:

| Bytes 0..1 | Frame | Length | When |
|------------|-------|--------|------|
| `AA BB` | Telemetry | 36 B fixed | ~100 Hz continuously after auth |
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
crc16 = CRC-16/CCITT over (type || len_lo || len_hi || payload)
len    <= 64
```

Common types: commands `0x01–0x05`, `0x23–0x27`; events `0x10–0x15`;
responses `0x80–0x85`. Reference implementation:
[`tools/stasys_proto.py`](../tools/stasys_proto.py). Send `data_mode = 2` via
`SET_CONFIG` if you want the legacy `AA BB`/`AA CC` streams disabled and only
use the framed protocol.

> **Do not** switch to line-oriented reading after `OK`. A `0x0A` byte inside
> a float payload looks like a newline to a naive text reader.

---

## 7. Failure handling

| Situation | Firmware behaviour | What the app sees |
|-----------|--------------------|-------------------|
| Wrong proof, attempts 1–2 | Stays connected; nonce unchanged | `FAIL\n`; retry with same nonce |
| Wrong proof, attempt 3 | Disconnects first | Socket closes; **no** `FAIL` |
| `PROOF` malformed / short / non-hex | Counts as failed attempt | `FAIL\n` or close on 3rd |
| `PROOF` line > 160 chars | Counts as failed attempt immediately | `FAIL\n` or close on 3rd |
| No `PROOF` within 10 s | Disconnect when the deadline is next evaluated (on incoming line) | Socket closes after you send |
| Second concurrent connection | New connection dropped | Immediate close |
| Any `esp_spp_write` failure | Resets auth state and disconnects | Socket closes |
| `READY` other than `v=3` | — | App should refuse to continue |

Retry policy: on `FAIL`, resend `PROOF` (attempts 1–2) with the **same nonce**.
On disconnect, close the socket, reconnect, and use the fresh `AUTH` line.

---

## 8. Development test vector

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

## 9. Manual test on device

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

## 10. Pitfalls

- **Use the MAC bytes verbatim.** The 6 bytes on the `AUTH` line are the
  identity. Re-parsing from `AA:BB:CC:DD:EE:FF` risks reordered bytes and a
  rejected proof.
- **One PROOF only.** After `OK`, the auth reader is closed; further text goes
  into the framed decoder.
- **Nonce is single-use per connection.** Never cache a proof.
- **Same nonce after `FAIL`.** The device does not re-issue a challenge.
- **The device does not push a timeout.** If you never send `PROOF`, you are
  not disconnected until you send something — add a client watchdog.
- **Keep leftover bytes.** The `OK\n` line and the first `AA BB` frame can
  arrive in the same SPP read.
- **Mixed frames after `OK`.** Reset on `AA` and branch on the second byte.
- **Float32 precision.** `0.1` reads back as `0.10000000149…`; compare with a
  tolerance.
- **Pairing required.** Open the socket only after bonding; the firmware
  rejects PIN pairing and auto-confirms SSP.
- **Salt drift.** App and firmware must ship the same salt. Rotate both
  together per product batch.

---

## 11. Security notes

- Blocks casual connections and passive sniffing without the shared salt.
- Payloads are **not encrypted**; the HMAC only gates access. Anyone who
  completes the handshake can read the stream.
- An active MITM can relay the handshake. Stronger guarantees need SSP
  numeric comparison with a display/keypad (out of scope for this hardware).
- The development salt (`bytes(range(32))`) is published in firmware and app
  source. Replace it before shipping.
- Provision per-device keys from protected storage if the threat model
  requires it; the current dev build derives the key from a shared salt + MAC.
