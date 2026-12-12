"""Decode STASYS Bluetooth SPP sensor packets.

The firmware emits a 36-byte binary frame. SPP is a byte stream, so Android
must accumulate bytes and parse complete frames rather than treating each read
callback as one packet.

Frame layout (little endian):
  0..1   AA BB synchronization header
  2..25  ax, ay, az, gx, gy, gz as six float32 values
  26..31 mag_x, mag_y, mag_z as three signed int16 values
  32..33 piezo as uint16
  34     battery as uint8
  35     XOR of bytes 2..34 (header and checksum excluded)

After SPP connects the firmware runs an HMAC challenge-response handshake
(``READY v=3``, ``AUTH``, ``PROOF``, ``OK``) before streaming 36-byte binary
packets. The receiver completes authentication first, then synchronizes on
``AA BB``.
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import re
import struct
import sys
from dataclasses import asdict, dataclass
from typing import Iterable

HEADER = b"\xAA\xBB"
HEADER_V2 = b"\xAA\xBC"
HEADER_FRAMED = b"\xAA\x55"
FRAMED_SYNC = HEADER_FRAMED
EVT_SHOT_DETECTED = 0x12
FRAME_SIZE = 36
FRAME_V2_SIZE = 44
CHECKSUM_OFFSET = 35
CHECKSUM_V2_OFFSET = 43
PAYLOAD_FORMAT = "<6f3hHB"
PAYLOAD_V2_SENSOR_FORMAT = "<6f"
PAYLOAD_V2_TAIL_FORMAT = "<3hHB"
PAYLOAD_V2_META_FORMAT = "<2I"
PAYLOAD_SIZE = struct.calcsize(PAYLOAD_FORMAT)
MAX_BUFFER_SIZE = max(FRAME_SIZE, FRAME_V2_SIZE) * 4

AUTH_VERSION = 3
AUTH_DOMAIN = b"STASYS-AUTH/v3"
AUTH_NONCE_SIZE = 32
AUTH_MAC_SIZE = 6
AUTH_TRANSCRIPT_SIZE = 52
AUTH_PROOF_SIZE = 32
AUTH_GREETING = re.compile(r"^READY v=(\d+)$")
AUTH_CHALLENGE = re.compile(r"^AUTH ([0-9a-fA-F]{64}) ([0-9a-fA-F]{12})$")

# Shared development salt (must match firmware `STASYS_AUTH_SALT`).
DEV_AUTH_SALT = bytes(range(32))


class AuthHandshakeError(RuntimeError):
    """Raised when the challenge-response handshake fails."""


def auth_transcript(identity: bytes, nonce: bytes) -> bytes:
    """Build the 52-byte transcript for protocol v3."""
    if len(identity) != AUTH_MAC_SIZE:
        raise ValueError(f"identity must be {AUTH_MAC_SIZE} bytes")
    if len(nonce) != AUTH_NONCE_SIZE:
        raise ValueError(f"nonce must be {AUTH_NONCE_SIZE} bytes")
    return AUTH_DOMAIN + identity + nonce


def auth_derive_key(salt: bytes, identity: bytes) -> bytes:
    return hmac.new(salt, identity, hashlib.sha256).digest()


def auth_proof(device_key: bytes, transcript: bytes) -> bytes:
    return hmac.new(device_key, transcript, hashlib.sha256).digest()


class PacketParseError(ValueError):
    """Raised when a complete frame is malformed."""


@dataclass(frozen=True)
class Packet:
    ax: float
    ay: float
    az: float
    gx: float
    gy: float
    gz: float
    mag_x: int
    mag_y: int
    mag_z: int
    piezo: int
    battery: int
    packet_seq: int | None = None
    timestamp_us: int | None = None


def checksum(frame_without_checksum: bytes) -> int:
    """Return the protocol XOR checksum for bytes 2 through 34."""
    if len(frame_without_checksum) != CHECKSUM_OFFSET:
        raise ValueError("expected 35 bytes before checksum")
    result = 0
    for value in frame_without_checksum[2:]:
        result ^= value
    return result


def encode_packet(packet: Packet) -> bytes:
    """Serialize a Packet exactly as the firmware serializer does."""
    payload = struct.pack(
        PAYLOAD_FORMAT,
        packet.ax, packet.ay, packet.az, packet.gx, packet.gy, packet.gz,
        packet.mag_x, packet.mag_y, packet.mag_z, packet.piezo, packet.battery,
    )
    frame = HEADER + payload
    return frame + bytes((checksum(frame),))


def parse_packet(frame: bytes) -> Packet:
    """Parse and validate exactly one 36-byte frame."""
    if len(frame) != FRAME_SIZE:
        raise PacketParseError(f"expected {FRAME_SIZE} bytes, got {len(frame)}")
    if frame[:2] != HEADER:
        raise PacketParseError("invalid packet header")
    expected = checksum(frame[:CHECKSUM_OFFSET])
    if frame[CHECKSUM_OFFSET] != expected:
        raise PacketParseError(
            f"invalid checksum: expected 0x{expected:02x}, "
            f"got 0x{frame[CHECKSUM_OFFSET]:02x}"
        )
    values = struct.unpack_from(PAYLOAD_FORMAT, frame, 2)
    return Packet(*values)


def checksum_v2(frame_without_checksum: bytes) -> int:
    if len(frame_without_checksum) != CHECKSUM_V2_OFFSET:
        raise ValueError("expected 43 bytes before checksum")
    result = 0
    for value in frame_without_checksum[2:]:
        result ^= value
    return result


def parse_packet_v2(frame: bytes) -> Packet:
    """Parse and validate exactly one 44-byte telemetry v2 frame (AA BC)."""
    if len(frame) != FRAME_V2_SIZE:
        raise PacketParseError(f"expected {FRAME_V2_SIZE} bytes, got {len(frame)}")
    if frame[:2] != HEADER_V2:
        raise PacketParseError("invalid v2 packet header")
    expected = checksum_v2(frame[:CHECKSUM_V2_OFFSET])
    if frame[CHECKSUM_V2_OFFSET] != expected:
        raise PacketParseError(
            f"invalid v2 checksum: expected 0x{expected:02x}, "
            f"got 0x{frame[CHECKSUM_V2_OFFSET]:02x}"
        )
    packet_seq, timestamp_us = struct.unpack_from(PAYLOAD_V2_META_FORMAT, frame, 2)
    ax, ay, az, gx, gy, gz = struct.unpack_from(PAYLOAD_V2_SENSOR_FORMAT, frame, 10)
    mag_x, mag_y, mag_z, piezo, battery = struct.unpack_from(PAYLOAD_V2_TAIL_FORMAT, frame, 34)
    return Packet(
        ax, ay, az, gx, gy, gz,
        mag_x, mag_y, mag_z, piezo, battery,
        packet_seq=packet_seq,
        timestamp_us=timestamp_us,
    )


def encode_packet_v2(
    packet_seq: int,
    timestamp_us: int,
    packet: Packet,
) -> bytes:
    """Serialize telemetry v2 (AA BC) matching firmware staysys_packet_v2_serialize."""
    frame = bytearray(FRAME_V2_SIZE)
    frame[0:2] = HEADER_V2
    struct.pack_into("<I", frame, 2, packet_seq & 0xFFFFFFFF)
    struct.pack_into("<I", frame, 6, timestamp_us & 0xFFFFFFFF)
    struct.pack_into(
        PAYLOAD_V2_SENSOR_FORMAT,
        frame,
        10,
        packet.ax,
        packet.ay,
        packet.az,
        packet.gx,
        packet.gy,
        packet.gz,
    )
    struct.pack_into(
        PAYLOAD_V2_TAIL_FORMAT,
        frame,
        34,
        packet.mag_x,
        packet.mag_y,
        packet.mag_z,
        packet.piezo,
        packet.battery,
    )
    frame[CHECKSUM_V2_OFFSET] = checksum_v2(bytes(frame[:CHECKSUM_V2_OFFSET]))
    return bytes(frame)


class PacketParser:
    """Incrementally recover valid packets from arbitrary SPP byte chunks."""

    def __init__(self, max_buffer_size: int = MAX_BUFFER_SIZE):
        if max_buffer_size < FRAME_SIZE:
            raise ValueError("max_buffer_size must be at least FRAME_SIZE")
        self._buffer = bytearray()
        self.max_buffer_size = max_buffer_size
        self.discarded_bytes = 0
        self.checksum_errors = 0
        self.invalid_frames = 0
        self.pending_shot_events: list[dict] = []

    def feed(self, chunk: bytes | bytearray | memoryview) -> list[Packet]:
        """Add bytes and return every complete valid packet now available."""
        self._buffer.extend(chunk)
        if len(self._buffer) > self.max_buffer_size:
            excess = len(self._buffer) - self.max_buffer_size
            del self._buffer[:excess]
            self.discarded_bytes += excess

        packets: list[Packet] = []
        while True:
            if not self._buffer or self._buffer[0] != HEADER[:1]:
                start = -1
                for idx, byte in enumerate(self._buffer):
                    if byte == HEADER[0]:
                        start = idx
                        break
                if start < 0:
                    self.discarded_bytes += len(self._buffer)
                    self._buffer.clear()
                    break
                if start:
                    del self._buffer[:start]
                    self.discarded_bytes += start
            if len(self._buffer) < 2:
                break
            if self._buffer[1] == HEADER_FRAMED[1]:
                from tools import stasys_proto as proto

                if len(self._buffer) < 5:
                    break
                payload_len = self._buffer[3] | (self._buffer[4] << 8)
                if payload_len > proto.MAX_PAYLOAD:
                    del self._buffer[0]
                    self.discarded_bytes += 1
                    continue
                frame_len = 7 + payload_len
                if len(self._buffer) < frame_len:
                    break
                crc_body = bytes(self._buffer[2 : 5 + payload_len])
                crc_rx = self._buffer[5 + payload_len] | (
                    self._buffer[6 + payload_len] << 8
                )
                if proto.crc16_ccitt(crc_body) != crc_rx:
                    del self._buffer[0]
                    self.discarded_bytes += 1
                    self.checksum_errors += 1
                    continue
                pkt_type = self._buffer[2]
                payload = bytes(self._buffer[5 : 5 + payload_len])
                if pkt_type == EVT_SHOT_DETECTED and len(payload) >= 40:
                    self.pending_shot_events.append(proto.decode_shot_detected(payload))
                del self._buffer[:frame_len]
                continue
            if self._buffer[1] == HEADER[1]:
                frame_size = FRAME_SIZE
                parse_fn = parse_packet
            elif self._buffer[1] == HEADER_V2[1]:
                frame_size = FRAME_V2_SIZE
                parse_fn = parse_packet_v2
            else:
                del self._buffer[0]
                self.discarded_bytes += 1
                continue
            if len(self._buffer) < frame_size:
                break
            candidate = bytes(self._buffer[:frame_size])
            try:
                packet = parse_fn(candidate)
            except PacketParseError as error:
                self.invalid_frames += 1
                if "checksum" in str(error):
                    self.checksum_errors += 1
                del self._buffer[0]
                self.discarded_bytes += 1
                continue
            del self._buffer[:frame_size]
            packets.append(packet)
        return packets

class SppReceiver:
    """Decode packets from a serial-like Bluetooth stream."""

    def __init__(
        self,
        serial_port,
        *,
        read_size: int = 256,
        salt: bytes | None = DEV_AUTH_SALT,
    ):
        if read_size <= 0:
            raise ValueError("read_size must be positive")
        self.serial = serial_port
        self.read_size = read_size
        self.salt = salt
        self._pending = bytearray()
        self._text = bytearray()
        self.parser = PacketParser()
        self.authenticated = False

    def _read(self) -> bytes:
        chunk = self.serial.read(self.read_size)
        if not chunk:
            raise TimeoutError("Bluetooth COM port closed or timed out")
        return bytes(chunk)

    def _line_iter(self, chunk: bytes):
        self._text.extend(chunk)
        while True:
            newline = self._text.find(b"\n")
            if newline < 0:
                break
            line = bytes(self._text[:newline]).strip()
            del self._text[:newline + 1]
            if line:
                yield line.decode("ascii", errors="strict")

    def authenticate(self) -> None:
        """Complete the READY/AUTH/PROOF/OK handshake before streaming."""
        if self.salt is None or len(self.salt) != 32:
            raise AuthHandshakeError("salt must be 32 bytes")
        nonce: bytes | None = None
        identity: bytes | None = None
        greeting_seen = False
        while identity is None:
            chunk = self._read()
            for line in self._line_iter(chunk):
                if not greeting_seen:
                    match = AUTH_GREETING.fullmatch(line)
                    if not match or int(match.group(1)) != AUTH_VERSION:
                        raise AuthHandshakeError(f"unsupported greeting: {line!r}")
                    greeting_seen = True
                    continue
                challenge = AUTH_CHALLENGE.fullmatch(line)
                if challenge is None:
                    raise AuthHandshakeError(f"expected AUTH line, got {line!r}")
                nonce = bytes.fromhex(challenge.group(1))
                identity = bytes.fromhex(challenge.group(2))
        device_key = auth_derive_key(self.salt, identity)
        transcript = auth_transcript(identity, nonce)
        proof = auth_proof(device_key, transcript)
        self.serial.write(b"PROOF " + proof.hex().encode("ascii") + b"\n")
        while True:
            chunk = self._read()
            for line in self._line_iter(chunk):
                if line == "OK":
                    self.authenticated = True
                    if self._text:
                        self._pending.extend(self._text)
                        self._text.clear()
                    return
                if line == "FAIL":
                    raise AuthHandshakeError("proof rejected")
                raise AuthHandshakeError(f"unexpected auth reply: {line!r}")

    def read_packets(self, limit: int | None = None) -> list[Packet]:
        if not self.authenticated:
            self.authenticate()
        packets: list[Packet] = []
        if self._pending:
            packets.extend(self.parser.feed(self._pending))
            self._pending.clear()
        while limit is None or len(packets) < limit:
            packets.extend(self.parser.feed(self._read()))
        return packets[:limit] if limit is not None else packets


def _serial_receiver(args) -> int:
    try:
        import serial
    except ImportError as error:
        raise ValueError("live COM mode requires pyserial; install it with: python -m pip install pyserial") from error
    connection = serial.Serial(args.port, baudrate=args.baud, timeout=args.timeout)
    try:
        receiver = SppReceiver(connection)
        for packet in receiver.read_packets(limit=args.count):
            print(json.dumps(asdict(packet)), flush=True)
    finally:
        connection.close()
    return 0


def _input_bytes(hex_text: str | None, path: str | None) -> bytes:
    if hex_text is not None and path is not None:
        raise ValueError("use either --hex or --file, not both")
    if hex_text is not None:
        return bytes.fromhex(hex_text)
    if path is not None:
        with open(path, "rb") as stream:
            return stream.read()
    return sys.stdin.buffer.read()


def _demo() -> int:
    packet = Packet(1.25, -2.5, 0.0, 0.1, -0.2, 3.5, -10, 20, 30, 4095, 87)
    frame = encode_packet(packet)
    parser = PacketParser()
    decoded: list[Packet] = []
    for piece in (b"noise", frame[:3], frame[3:19], frame[19:]):
        decoded.extend(parser.feed(piece))
    print(json.dumps([asdict(item) for item in decoded], indent=2))
    print(f"frame_hex={frame.hex()}", file=sys.stderr)
    return 0


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hex", dest="hex_text", help="hexadecimal SPP bytes")
    parser.add_argument("--file", help="read binary SPP bytes from a file")
    parser.add_argument("--demo", action="store_true", help="run a fragmented-input demo")
    parser.add_argument("--port", help="read live packets from a Bluetooth Windows COM port")
    parser.add_argument("--baud", type=int, default=115200, help="nominal COM baud rate")
    parser.add_argument("--timeout", type=float, default=1.0, help="COM read timeout in seconds")
    parser.add_argument("--count", type=int, help="stop after this many packets")
    args = parser.parse_args(argv)
    if args.demo:
        return _demo()
    if args.port:
        try:
            return _serial_receiver(args)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    if args.count is not None:
        parser.error("--count requires --port")
    try:
        packets = PacketParser().feed(_input_bytes(args.hex_text, args.file))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps([asdict(packet) for packet in packets], indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
