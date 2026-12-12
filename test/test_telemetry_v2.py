import struct
import unittest

HEADER_V2 = (0xAA, 0xBC)
FRAME_V2_SIZE = 44
SENSOR_FORMAT = "<6f"
TAIL_FORMAT = "<3hHB"
META_FORMAT = "<2I"


def checksum_v2(frame_without_checksum: bytes) -> int:
    if len(frame_without_checksum) != 43:
        raise ValueError("expected 43 bytes before checksum")
    result = 0
    for value in frame_without_checksum[2:]:
        result ^= value
    return result


def encode_telemetry_v2(
    packet_seq: int,
    timestamp_us: int,
    ax: float,
    ay: float,
    az: float,
    gx: float,
    gy: float,
    gz: float,
    mag_x: int,
    mag_y: int,
    mag_z: int,
    piezo: int,
    battery: int,
) -> bytes:
    buf = bytearray(FRAME_V2_SIZE)
    buf[0], buf[1] = HEADER_V2
    struct.pack_into("<I", buf, 2, packet_seq & 0xFFFFFFFF)
    struct.pack_into("<I", buf, 6, timestamp_us & 0xFFFFFFFF)
    struct.pack_into(SENSOR_FORMAT, buf, 10, ax, ay, az, gx, gy, gz)
    struct.pack_into(TAIL_FORMAT, buf, 34, mag_x, mag_y, mag_z, piezo, battery)
    buf[43] = checksum_v2(bytes(buf[:43]))
    return bytes(buf)


def decode_telemetry_v2(frame: bytes) -> dict:
    if len(frame) != FRAME_V2_SIZE:
        raise ValueError("bad length")
    if tuple(frame[:2]) != HEADER_V2:
        raise ValueError("bad header")
    expected = checksum_v2(frame[:43])
    if frame[43] != expected:
        raise ValueError("bad checksum")
    packet_seq, timestamp_us = struct.unpack_from(META_FORMAT, frame, 2)
    ax, ay, az, gx, gy, gz = struct.unpack_from(SENSOR_FORMAT, frame, 10)
    mag_x, mag_y, mag_z, piezo, battery = struct.unpack_from(TAIL_FORMAT, frame, 34)
    return {
        "packet_seq": packet_seq,
        "timestamp_us": timestamp_us,
        "ax": ax,
        "ay": ay,
        "az": az,
        "gx": gx,
        "gy": gy,
        "gz": gz,
        "mag_x": mag_x,
        "mag_y": mag_y,
        "mag_z": mag_z,
        "piezo": piezo,
        "battery": battery,
    }


class TelemetryV2Test(unittest.TestCase):
    def test_roundtrip_and_monotonic_seq(self):
        frames = []
        for seq in range(3):
            frames.append(
                encode_telemetry_v2(
                    seq,
                    10000 * seq,
                    1.0,
                    2.0,
                    3.0,
                    0.1,
                    0.2,
                    0.3,
                    10,
                    -20,
                    30,
                    100 + seq,
                    99,
                )
            )
        decoded = [decode_telemetry_v2(f) for f in frames]
        self.assertEqual([d["packet_seq"] for d in decoded], [0, 1, 2])

    def test_xor_rejects_corrupt_byte(self):
        frame = bytearray(encode_telemetry_v2(1, 50, 0, 0, 9.81, 0, 0, 0, 0, 0, 0, 0, 80))
        frame[20] ^= 0x55
        with self.assertRaises(ValueError):
            decode_telemetry_v2(bytes(frame))


if __name__ == "__main__":
    unittest.main()
