"""Fixed wire examples for the bundled host codec."""
import struct
import unittest

from tools import stasys_proto as proto


class StasysProtoTest(unittest.TestCase):
    def check_frame(self, kind, payload, hex_bytes):
        wire = bytes.fromhex(hex_bytes)
        self.assertEqual(proto.encode(kind, payload), wire)
        self.assertEqual(list(proto.decode_stream(wire)), [(kind, payload)])

    def test_cal_status_payload(self):
        self.check_frame(proto.RSP_CAL_STATUS, bytes([75, 1, 0]),
                         "aa 55 84 03 00 4b 01 00 2e ec")

    def test_mag_offset_payload(self):
        self.check_frame(proto.CMD_SET_MAG_OFFSET, struct.pack("<hhh", 10, -20, 30),
                         "aa 55 27 06 00 0a 00 ec ff 1e 00 2b 2c")

    def test_calibrate_start_no_payload(self):
        self.check_frame(proto.CMD_CALIBRATE_START, b"", "aa 55 23 00 00 0a 13")

    def test_empty_payload_roundtrip(self):
        self.check_frame(proto.CMD_GET_INFO, b"", "aa 55 03 00 00 cc 95")

    def test_ack_payload(self):
        self.check_frame(proto.RSP_ACK, bytes([proto.CMD_GET_INFO, 0]),
                         "aa 55 83 02 00 03 00 35 65")


if __name__ == "__main__":
    unittest.main()
