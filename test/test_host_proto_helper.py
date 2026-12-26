import struct
import os
import sys
import unittest
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
import stasys_proto as proto  # noqa: E402


class HostProtoHelperTest(unittest.TestCase):
    def test_roundtrip(self):
        wire = proto.encode(proto.CMD_GET_INFO)
        self.assertEqual(list(proto.decode_stream(wire)), [(proto.CMD_GET_INFO, b"")])

    def test_crc_rejects_corruption(self):
        wire = bytearray(proto.encode(proto.CMD_SET_MAG_OFFSET, b"\x01\x02\x03\x04\x05\x06"))
        wire[-1] ^= 0xFF
        self.assertEqual(list(proto.decode_stream(bytes(wire))), [])

    def test_mag_offset_command(self):
        wire = proto.command_set_mag_offset(10, -20, 30)
        decoded = list(proto.decode_stream(wire))
        self.assertEqual(decoded[0][0], proto.CMD_SET_MAG_OFFSET)
        self.assertEqual(len(decoded[0][1]), 6)

    def test_calibration_decode(self):
        payload = bytearray(23)
        # accel_bias_x = 3 at offset 0, mount_mode at offset 20
        payload[0:2] = (3).to_bytes(2, "little", signed=True)
        payload[20] = 5
        payload[21] = 1
        out = proto.decode_calibration(bytes(payload))
        self.assertEqual(out["accel_bias_x"], 3)
        self.assertEqual(out["mount_mode"], 5)
        self.assertEqual(out["is_calibrated"], 1)

    def test_calibration_wire_examples(self):
        request = 0x12345678
        payload = struct.pack("<BBBBBII", 0, 100, 1, 100, 1, 1, request)
        guide = (Path(__file__).resolve().parents[1] / "docs/STASYS_AUTH_PROTOCOL.md").read_text(encoding="utf-8")
        vectors = {
            "GET_INFO": proto.encode(proto.CMD_GET_INFO),
            "START": proto.encode(proto.CMD_CALIBRATE_START),
            "STATUS": proto.encode(proto.CMD_CALIBRATE_STATUS),
            "DETAIL": proto.command_cal_detail(request),
            "ACK": proto.encode(proto.RSP_ACK, bytes([proto.CMD_CALIBRATE_START, 0])),
            "DONE": proto.encode(proto.EVT_CALIBRATION_DONE, bytes([100, 1])),
            "DETAIL_REPLY": proto.encode(proto.RSP_CAL_DETAIL, payload),
            "READBACK": proto.encode(proto.CMD_GET_CALIBRATION),
        }
        for label, frame in vectors.items():
            self.assertRegex(guide, rf"(?m)^{label} += {frame.hex(' ')}$")
        self.assertEqual(proto.decode_cal_detail(payload), {
            "phase": 0, "progress": 100, "result": 1,
            "saved_quality": 100, "is_calibrated": 1,
            "attempt_id": 1, "request_id": request,
        })

    def test_analytics_decode(self):
        # ts=12345, shot=7, rms=250, jerk=120, az_mg=-40, samples=200, reserved=0
        payload = b"\x39\x30\x00\x00\x07\x00\xfa\x00\x78\x00\xd8\xff\xc8\x00"
        out = proto.decode_shot_analytics(payload)
        self.assertEqual(out["shot_number"], 7)
        self.assertEqual(out["mean_accel_z_mg"], -40)
        self.assertEqual(out["window_samples"], 200)


if __name__ == "__main__":
    unittest.main()
