import re
from pathlib import Path
import struct
import unittest

from tools.stasys_packet import (
    AUTH_DOMAIN as DOMAIN, DEV_AUTH_SALT as SALT,
    auth_derive_key as device_key, auth_proof, auth_transcript,
)

GUIDE = (Path(__file__).resolve().parents[1] / "docs" / "STASYS_AUTH_PROTOCOL.md").read_text(encoding="utf-8")
MAC = bytes([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF])
NONCE = bytes(range(32))


def proof(salt, mac, nonce):
    return auth_proof(device_key(salt, mac), auth_transcript(mac, nonce))


class AuthVectorTest(unittest.TestCase):
    """Compare the guide with the host implementation and fixed known answers."""

    def test_documented_values(self):
        for field, value in [
            ("transcript", auth_transcript(MAC, NONCE)),
            ("device_key", device_key(SALT, MAC)),
            ("proof", proof(SALT, MAC, NONCE)),
        ]:
            self.assertRegex(GUIDE, rf"(?m)^{field} += {value.hex()}$")

    def test_domain_is_14_ascii_bytes(self):
        self.assertEqual(len(DOMAIN), 14)
        self.assertTrue(all(b < 0x80 for b in DOMAIN))

    def test_device_key_vector(self):
        self.assertEqual(
            device_key(SALT, MAC).hex(),
            "9862154b3096295d691c3fc60e91864fe64aaadfbdc9562f5e7ae0207c6e493f",
        )

    def test_proof_vector(self):
        self.assertEqual(
            proof(SALT, MAC, NONCE).hex(),
            "ec5a7a2972cb6a8ad4efd676535c63ae61d47c72bd82706edde7897a150ba8d9",
        )

    def test_wrong_salt_changes_proof(self):
        other = bytes(32)
        self.assertNotEqual(proof(other, MAC, NONCE), proof(SALT, MAC, NONCE))

    def test_fresh_nonce_changes_proof(self):
        self.assertNotEqual(proof(SALT, MAC, bytes(32)), proof(SALT, MAC, NONCE))


class ShotFrameTest(unittest.TestCase):
    """AA CC shot-event frame as consumed by the Android parser."""

    def build(self, payload: bytes) -> bytes:
        frame = bytearray(b"\xAA\xCC" + payload + b"\x00")
        checksum = 0
        for value in frame[2:-1]:
            checksum ^= value
        frame[-1] = checksum
        return bytes(frame)

    def test_shot_frame_is_31_bytes(self):
        payload = struct.pack("<IHH6h3hbb", 1234, 7, 900, 1, 2, 3, 4, 5, 6, 10, 20, 30, 0, 1)
        self.assertEqual(len(payload), 28)
        frame = self.build(payload)
        self.assertEqual(len(frame), 31)
        self.assertEqual(frame[:2], b"\xAA\xCC")

    def test_shot_frame_checksum_roundtrip(self):
        payload = struct.pack("<IHH6h3hbb", 1234, 7, 900, 1, 2, 3, 4, 5, 6, 10, 20, 30, 0, 1)
        frame = self.build(payload)
        checksum = 0
        for value in frame[2:-1]:
            checksum ^= value
        self.assertEqual(checksum, frame[30])


class StreamMultiplexTest(unittest.TestCase):
    """Post-OK stream can interleave AA BB, AA CC, and AA 55 frames."""

    def test_tags_are_distinct(self):
        tags = re.findall(r"(?m)^\| `(AA [A-F0-9]{2})` \|", GUIDE)
        self.assertCountEqual(tags, ["AA BB", "AA CC", "AA 55"])

    def test_parser_selection_logic(self):
        def kind(buf, i):
            if buf[i] != 0xAA:
                return None
            nxt = buf[i + 1]
            return {0xBB: "telemetry", 0xCC: "shot", 0x55: "framed"}.get(nxt)

        buf = b"\x00\xAA\xBB" + b"\x01\xAA\xCC" + b"\x02\xAA\x55"
        found = [kind(buf, i) for i in range(len(buf) - 1) if kind(buf, i)]
        self.assertEqual(found, ["telemetry", "shot", "framed"])


if __name__ == "__main__":
    unittest.main()
