import struct
import unittest

SYNC = (0xAA, 0x55)
STAYSYS_PKT_CMD_GET_INFO = 0x03
STAYSYS_PKT_RSP_ACK = 0x83
STAYSYS_PKT_CMD_CALIBRATE_START = 0x23
STAYSYS_PKT_CMD_SET_MAG_OFFSET = 0x27
STAYSYS_PKT_RSP_CAL_STATUS = 0x84
STAYSYS_PKT_EVT_CALIBRATION_DONE = 0x14


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_packet(pkt_type: int, payload: bytes) -> bytes:
    header = bytes([pkt_type, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF]) + payload
    crc = crc16_ccitt(header)
    return bytes(SYNC) + header + struct.pack("<H", crc)


def decode_stream(buf: bytes):
    packets = []
    i = 0
    while i < len(buf):
        if buf[i] != SYNC[0]:
            i += 1
            continue
        if i + 1 >= len(buf) or buf[i + 1] != SYNC[1]:
            i += 1
            continue
        if i + 6 > len(buf):
            break
        ptype = buf[i + 2]
        plen = buf[i + 3] | (buf[i + 4] << 8)
        end = i + 5 + plen + 2
        if end > len(buf):
            break
        payload = buf[i + 5 : i + 5 + plen]
        crc_rx = buf[i + 5 + plen] | (buf[i + 6 + plen] << 8)
        hdr = buf[i + 2 : i + 5 + plen]
        if crc16_ccitt(hdr) != crc_rx:
            i += 1
            continue
        packets.append((ptype, payload))
        i = end
    return packets


class CalProtoTest(unittest.TestCase):
    def test_cal_status_payload(self):
        payload = bytes([75, 1, 0])
        wire = encode_packet(STAYSYS_PKT_RSP_CAL_STATUS, payload)
        decoded = decode_stream(wire)
        self.assertEqual(decoded[0][0], STAYSYS_PKT_RSP_CAL_STATUS)
        self.assertEqual(decoded[0][1], payload)

    def test_mag_offset_payload(self):
        import struct
        payload = struct.pack("<hhh", 10, -20, 30)
        wire = encode_packet(STAYSYS_PKT_CMD_SET_MAG_OFFSET, payload)
        decoded = decode_stream(wire)
        self.assertEqual(decoded[0][0], STAYSYS_PKT_CMD_SET_MAG_OFFSET)
        self.assertEqual(decoded[0][1], payload)

    def test_calibrate_start_no_payload(self):
        wire = encode_packet(STAYSYS_PKT_CMD_CALIBRATE_START, b"")
        decoded = decode_stream(wire)
        self.assertEqual(decoded, [(STAYSYS_PKT_CMD_CALIBRATE_START, b"")])


class StasysProtoTest(unittest.TestCase):
    def test_empty_payload_roundtrip(self):
        wire = encode_packet(STAYSYS_PKT_CMD_GET_INFO, b"")
        decoded = decode_stream(wire)
        self.assertEqual(decoded, [(STAYSYS_PKT_CMD_GET_INFO, b"")])

    def test_ack_payload(self):
        payload = struct.pack("BB", STAYSYS_PKT_CMD_GET_INFO, 0)
        wire = encode_packet(STAYSYS_PKT_RSP_ACK, payload)
        decoded = decode_stream(wire)
        self.assertEqual(len(decoded), 1)
        self.assertEqual(decoded[0][0], STAYSYS_PKT_RSP_ACK)
        self.assertEqual(decoded[0][1], payload)


if __name__ == "__main__":
    unittest.main()
