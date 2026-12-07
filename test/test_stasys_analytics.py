import math
import struct
import unittest

GYRO_LSB_PER_DPS = 65.5
DEG2RAD = 0.0174532925
ACCEL_LSB_PER_G = 8192.0
RING = 250


class AnalyticsMathTest(unittest.TestCase):
    def test_gyro_rms(self):
        gyro_dps = [10.0, -10.0, 10.0, -10.0]
        rad = [(g / GYRO_LSB_PER_DPS) * DEG2RAD for g in gyro_dps]
        raw = [int(r * GYRO_LSB_PER_DPS / DEG2RAD) for r in rad]
        rms = math.sqrt(sum(((x / GYRO_LSB_PER_DPS) * DEG2RAD) ** 2 for x in raw) / len(raw))
        expected = math.sqrt(sum(r * r for r in rad) / len(rad))
        self.assertAlmostEqual(rms, expected, places=3)
        self.assertGreater(rms, 0.0)

    def test_ring_wraps(self):
        ring = [0] * RING
        head = 0
        count = 0
        for i in range(RING * 2 + 7):
            ring[head] = i
            head = (head + 1) % RING
            count = min(count + 1, RING)
        self.assertEqual(count, RING)
        self.assertEqual(head, (RING * 2 + 7) % RING)

    def test_payload_layout(self):
        payload = struct.pack("<IHHHhBB", 1234, 5, 250, 120, -40, 200, 0)
        self.assertEqual(len(payload), 14)
        ts, shot, rms, jerk, az, samples, res = struct.unpack("<IHHHhBB", payload)
        self.assertEqual((ts, shot, rms, jerk, az, samples), (1234, 5, 250, 120, -40, 200))


if __name__ == "__main__":
    unittest.main()
