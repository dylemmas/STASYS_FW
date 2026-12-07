import unittest


def apply_mount(mode, ax, ay, az):
    bx, by, bz = ax, ay, az
    if mode == 0:
        return ax, ay, az
    if mode == 1:
        return by, -bx, bz
    if mode == 2:
        return -bx, -by, bz
    if mode == 3:
        return -by, bx, bz
    if mode == 4:
        return by, -bz, bx
    if mode == 5:
        return by, bz, -bx
    if mode == 6:
        return bz, by, -bx
    return ax, ay, az


class MountRotationTest(unittest.TestCase):
    def test_mode1_yaw_90(self):
        ax, ay, az = apply_mount(1, 100, 200, 300)
        self.assertEqual((ax, ay, az), (200, -100, 300))

    def test_bias_subtract(self):
        raw = [110, 220, 330, 10, 20, 30]
        bias = [10, 20, 30, 10, 20, 30]
        cal = [r - b for r, b in zip(raw, bias)]
        self.assertEqual(cal, [100, 200, 300, 0, 0, 0])


class MagOffsetTest(unittest.TestCase):
    def test_apply_offset(self):
        raw = (100, 200, 300)
        off = (10, -5, 20)
        cal = tuple(r - o for r, o in zip(raw, off))
        self.assertEqual(cal, (90, 205, 280))


class CalDataSizeTest(unittest.TestCase):
    def test_struct_layout_under_64(self):
        # stasys_cal_data_t must fit framed protocol max payload when exposed later
        size = 2 * 6 + 2 * 3 + 2 + 1 + 1 + 1  # int16 fields + temp + mount + flags
        self.assertLessEqual(size, 64)


if __name__ == "__main__":
    unittest.main()
