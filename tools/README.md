# STASYS Bluetooth packet guide

**Full parsing guides (auth + v1/v2 telemetry + framed protocol):**

- Python / desktop: [../docs/STASYS_PARSING_GUIDE_PYTHON.md](../docs/STASYS_PARSING_GUIDE_PYTHON.md)
- Android / Flutter: [../docs/STASYS_PARSING_GUIDE_ANDROID.md](../docs/STASYS_PARSING_GUIDE_ANDROID.md)

This file focuses on legacy **36-byte `AA BB`** frames and CLI usage. See the guides above for `AA BC` (v2), `AA 55` (commands/events), and interleaved SPP parsing.

`stasys_packet.py` is a reference decoder for the firmware's Bluetooth Classic
Serial Port Profile (SPP) stream. It can decode offline captures or read live
from a Windows Bluetooth outgoing COM port. The live mode requires `pyserial`.

## Live Windows COM-port usage

Note the **Outgoing** Bluetooth COM port for the STASYS device. Do not use the
USB COM port used by PlatformIO for flashing and firmware logs. Install the
optional serial dependency:

```text
python -m pip install pyserial
```

Start a live receiver:

```text
python tools/stasys_packet.py --port COM7
```

To stop after a fixed number of packets:

```text
python tools/stasys_packet.py --port COM7 --count 10
```

The default 115200 baud value is nominal for a virtual Bluetooth COM port. The
receiver treats the connection as an arbitrary byte stream and handles
fragmented reads, multiple frames in one read, and resynchronization.

## Transport

The firmware does not require Bluetooth link authentication/encryption, but it
does require an application-level proof exchange. After connection it sends
`READY v=3\n` followed by `AUTH <64-hex-nonce> <12-hex-mac>\n`. The receiver
answers with `PROOF <64-hex-hmac>\n` and the firmware replies `OK\n`; only then
are binary sensor frames streamed. The receiver performs this handshake
automatically before synchronizing on the `AA BB` packet header. Host operating
systems may still apply their own Bluetooth pairing policies.

The full handshake, including the transcript layout and the shared salt, is
documented in [../docs/STASYS_AUTH_PROTOCOL_PYTHON.md](../docs/STASYS_AUTH_PROTOCOL_PYTHON.md).

## Frame format

Every sensor frame is exactly 36 bytes:

| Offset | Size | Type | Field |
| ---: | ---: | --- | --- |
| 0 | 2 | bytes | Header `AA BB` |
| 2 | 4 | little-endian `float32` | `ax` |
| 6 | 4 | little-endian `float32` | `ay` |
| 10 | 4 | little-endian `float32` | `az` |
| 14 | 4 | little-endian `float32` | `gx` |
| 18 | 4 | little-endian `float32` | `gy` |
| 22 | 4 | little-endian `float32` | `gz` |
| 26 | 2 | little-endian signed `int16` | `mag_x` |
| 28 | 2 | little-endian signed `int16` | `mag_y` |
| 30 | 2 | little-endian signed `int16` | `mag_z` |
| 32 | 2 | little-endian unsigned `uint16` | `piezo` |
| 34 | 1 | unsigned `uint8` | `battery` |
| 35 | 1 | `uint8` | XOR checksum |

The checksum is:

```text
checksum = byte[2] XOR byte[3] XOR ... XOR byte[34]
```

The header and checksum byte are not included in the XOR. Reject a frame with
a wrong header, wrong length, or wrong checksum.

## Android implementation notes

See [../docs/STASYS_PARSING_GUIDE_ANDROID.md](../docs/STASYS_PARSING_GUIDE_ANDROID.md) for v2, framed protocol, and demux. Below: v1-only quick reference.

Use a persistent `ByteArray` or ring buffer. Append every received SPP chunk,
search for `AA BB`, wait until 36 bytes are available, validate the checksum,
then remove exactly one frame and repeat. On a checksum failure, advance one
byte and search again so the next valid frame can be recovered.

The equivalent Java/Kotlin payload layout is:

```text
ByteBuffer.order(ByteOrder.LITTLE_ENDIAN)
getFloat() six times             // ax, ay, az, gx, gy, gz
getShort() three times            // signed mag_x, mag_y, mag_z
getShort().toInt() and 0xffff    // unsigned piezo
get().toInt() and 0xff           // unsigned battery
```

The firmware currently converts acceleration to metres per second squared and
gyroscope values to radians per second before serialization. Magnetometer and
piezo values are raw sensor counts. Battery is a percentage from 0 to 100.

## Python usage

Decode hex captured from SPP:

```text
python tools/stasys_packet.py --hex "aabb..."
```

Decode a binary capture:

```text
python tools/stasys_packet.py --file capture.bin
```

Run the fragmented-input demonstration:

```text
python tools/stasys_packet.py --demo
```
