# STASYS Bluetooth Auth Protocol (v3)

App-layer HMAC challenge-response before binary sensor frames are sent.
Bluetooth SPP stays open (`ESP_SPP_SEC_NONE`); only authenticated clients get telemetry.

For Python receivers and host tooling, see [STASYS_AUTH_PROTOCOL_PYTHON.md](STASYS_AUTH_PROTOCOL_PYTHON.md).

After authentication, binary parsing (telemetry v1/v2, framed events, demux): [STASYS_PARSING_GUIDE_ANDROID.md](STASYS_PARSING_GUIDE_ANDROID.md) (this doc’s audience) and [STASYS_PARSING_GUIDE_PYTHON.md](STASYS_PARSING_GUIDE_PYTHON.md).

## Handshake lines

All text lines end with `\n`. A trailing `\r` is ignored.

| Direction | Line | Meaning |
|-----------|------|---------|
| Firmware → App | `READY v=3\n` | Protocol version |
| Firmware → App | `AUTH <64-hex-nonce> <12-hex-mac>\n` | Challenge |
| App → Firmware | `PROOF <64-hex-hmac>\n` | Response |
| Firmware → App | `OK\n` | Success — stream may start |
| Firmware → App | `FAIL\n` | Bad proof (up to 3 tries) |

Parameters:

- Nonce: 32 random bytes (`esp_random()` on device), hex-encoded (64 chars).
- MAC: 6-byte Bluetooth MAC (`ESP_MAC_BT`), hex-encoded (12 chars). **Use these bytes verbatim** — do not re-parse from the Android UI string.
- Proof: 32-byte HMAC-SHA-256, hex-encoded (64 chars).
- Handshake timeout: 10 s per connection; 3 failed proofs → disconnect.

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

Dart (`package:crypto`):

```dart
final deviceKey = Hmac(sha256, salt).convert(identity).bytes;
final transcript = StasysProtocol.buildTranscript(identity, nonce);
final proof = Hmac(sha256, deviceKey).convert(transcript).bytes;
await connection.output.add(utf8.encode(StasysProtocol.proofLine(proof)));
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

Stream parsing: accumulate bytes; resync on `AA BB`; verify XOR; do not treat each SPP read as one frame.

## Android integration checklist

1. Read lines until `READY v=3`.
2. Read `AUTH` line; decode nonce (32 B) and identity (6 B).
3. Load the same 32-byte `SALT` as firmware (`lib/services/stasys_auth_config.dart`).
4. Compute `PROOF` and write `PROOF <hex>\n`.
5. Wait for `OK\n` (or handle `FAIL\n` / timeout).
6. Only then parse binary frames from the same byte stream.

`StasysStreamDecoder` in the app implements this state machine. Legacy firmware with `READY v=2\n` only skips steps 2–5.

## Development test vector

```text
SALT       = 00 01 02 ... 1f  (32 bytes)
BT_MAC     = aa bb cc dd ee ff
nonce      = 00 01 02 ... 1f  (32 bytes)
transcript = 5354415359532d415554482f7633aabbccddeeff000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f
device_key = 9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f
proof      = ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9
```

## Security notes

- Stops casual pairing and passive sniffing without the shared salt.
- Active MITM can still relay the handshake; stronger models need SSP numeric comparison (out of scope).
- Rotate `SALT` per product batch in firmware and app together.
