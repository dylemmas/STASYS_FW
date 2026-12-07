import struct
import unittest

STASYS_SHOT_PACKET_SIZE = 31
HEADER = (0xAA, 0xCC)

def jerk_magnitude(ax, ay, az, px, py, pz):
    return abs(ax - px) + abs(ay - py) + abs(az - pz)


def sample_passes(piezo_filtered, ax, ay, az, px, py, pz, piezo_thr, jerk_thr):
    return piezo_filtered >= piezo_thr and jerk_magnitude(ax, ay, az, px, py, pz) >= jerk_thr


class ShotPacketLayoutTest(unittest.TestCase):
    def test_wire_size(self):
        payload_len = 4 + 2 + 2 + 6 * 2 + 6 + 2  # ts, shot, piezo, accel, gyro, mag, recoil
        self.assertEqual(2 + payload_len + 1, STASYS_SHOT_PACKET_SIZE)

    def test_xor_checksum(self):
        buf = bytearray(STASYS_SHOT_PACKET_SIZE)
        buf[0], buf[1] = HEADER
        struct.pack_into("<I", buf, 2, 12345)
        struct.pack_into("<H", buf, 6, 1)
        struct.pack_into("<H", buf, 8, 900)
        buf[30] = 0
        for i in range(2, 30):
            buf[30] ^= buf[i]
        self.assertNotEqual(buf[30], 0)


class JerkThresholdTest(unittest.TestCase):
    def test_pass_fail(self):
        self.assertTrue(sample_passes(850, 100, 0, 0, 0, 0, 0, 800, 50))
        self.assertFalse(sample_passes(700, 100, 0, 0, 0, 0, 0, 800, 50))


if __name__ == "__main__":
    unittest.main()
