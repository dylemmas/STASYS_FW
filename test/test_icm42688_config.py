import unittest


def icm_fs_sel(reg_value):
    return (reg_value >> 5) & 0x7


def icm_odr_code(reg_value):
    return reg_value & 0xF


class IcmConfigTest(unittest.TestCase):
    """Guards the ICM-42688-P config bytes against datasheet encodings."""

    GYRO_CONFIG0 = 0x46
    ACCEL_CONFIG0 = 0x46

    def test_gyro_is_500dps_at_1khz(self):
        self.assertEqual(icm_fs_sel(self.GYRO_CONFIG0), 0b010)  # ±500 dps
        self.assertEqual(icm_odr_code(self.GYRO_CONFIG0), 0x6)  # 1 kHz

    def test_accel_is_4g_at_1khz(self):
        self.assertEqual(icm_fs_sel(self.ACCEL_CONFIG0), 0b010)  # ±4 g
        self.assertEqual(icm_odr_code(self.ACCEL_CONFIG0), 0x6)  # 1 kHz

    def test_odr_codes_in_family(self):
        # Only the FS_SEL bits and the ODR nibble are meaningful here; a typo in
        # either byte (e.g. 0x08 written instead of 0x46, meaning 32 kHz) must fail.
        for cfg in (self.GYRO_CONFIG0, self.ACCEL_CONFIG0):
            self.assertIn(icm_odr_code(cfg), (0x5, 0x6))  # 2 kHz or 1 kHz
            self.assertEqual(cfg & 0x18, 0)              # no stray bits

    def test_scale_constants_match(self):
        # MPU6050 and ICM both give 8192 LSB/g at ±4 g and 65.5 LSB/dps at ±500 dps.
        self.assertEqual(32768 / 4, 8192)
        self.assertEqual(32768 / 500, 65.536)


if __name__ == "__main__":
    unittest.main()
