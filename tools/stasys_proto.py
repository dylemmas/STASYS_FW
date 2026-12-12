"""Host-side helper for the STASYS framed SPP protocol (sync 0xAA 0x55)."""

import struct

SYNC = b"\xAA\x55"
MAX_PAYLOAD = 64

CMD_START_SESSION = 0x01
CMD_STOP_SESSION = 0x02
CMD_GET_INFO = 0x03
CMD_GET_CONFIG = 0x04
CMD_SET_CONFIG = 0x05
CMD_CALIBRATE_START = 0x23
CMD_CALIBRATE_STATUS = 0x24
CMD_SET_MOUNT_MODE = 0x25
CMD_GET_CALIBRATION = 0x26
CMD_SET_MAG_OFFSET = 0x27

EVT_SESSION_STARTED = 0x10
EVT_SESSION_STOPPED = 0x11
EVT_SHOT_DETECTED = 0x12
EVT_CALIBRATION_DONE = 0x14
EVT_SHOT_ANALYTICS = 0x15

RSP_ERROR = 0x80
RSP_INFO = 0x81
RSP_CONFIG = 0x82
RSP_ACK = 0x83
RSP_CAL_STATUS = 0x84
RSP_CALIBRATION = 0x85

FEATURE_LEGACY_STREAM = 0x0040
FEATURE_CALIBRATED = 0x0080
FEATURE_SHOT_EVENTS = 0x0100
FEATURE_SHOT_ANALYTICS = 0x0200
FEATURE_TELEMETRY_V2 = 0x0400
FEATURE_SHOT_TIMING = 0x0800


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def encode(pkt_type: int, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too large")
    body = bytes([pkt_type, len(payload) & 0xFF, len(payload) >> 8]) + payload
    return SYNC + body + struct.pack("<H", crc16_ccitt(body))


def decode_stream(buffer: bytes):
    """Yield (type, payload) tuples; silently drops corrupt/malformed frames."""
    index = 0
    while index + 6 <= len(buffer):
        if buffer[index:index + 2] != SYNC:
            index += 1
            continue
        pkt_type = buffer[index + 2]
        length = buffer[index + 3] | (buffer[index + 4] << 8)
        if length > MAX_PAYLOAD or index + 7 + length > len(buffer):
            index += 1
            continue
        payload = buffer[index + 5:index + 5 + length]
        got = buffer[index + 5 + length] | (buffer[index + 6 + length] << 8)
        if crc16_ccitt(buffer[index + 2:index + 5 + length]) != got:
            index += 1
            continue
        yield pkt_type, payload
        index += 7 + length


def decode_shot_detected(payload: bytes):
    (
        ts,
        break_ts,
        break_seq,
        pkt_seq_confirm,
        shot,
        piezo_peak,
        ax,
        ay,
        az,
        gx,
        gy,
        gz,
        mx,
        my,
        mz,
        recoil_axis,
        recoil_sign,
    ) = struct.unpack("<III IHHhhhhhhhhhbb", payload[:40])
    return {
        "timestamp_us": ts,
        "break_timestamp_us": break_ts,
        "break_sample_seq": break_seq,
        "packet_seq_at_confirm": pkt_seq_confirm,
        "shot_number": shot,
        "piezo_peak": piezo_peak,
        "accel_peak_x": ax,
        "accel_peak_y": ay,
        "accel_peak_z": az,
        "gyro_peak_x": gx,
        "gyro_peak_y": gy,
        "gyro_peak_z": gz,
        "mag_x": mx,
        "mag_y": my,
        "mag_z": mz,
        "recoil_axis": recoil_axis,
        "recoil_sign": recoil_sign,
    }


def decode_shot_analytics(payload: bytes):
    ts, shot, gyro_rms, jerk, az_mg, samples, _res = struct.unpack("<IHHHhBB", payload)
    return {
        "timestamp_us": ts,
        "shot_number": shot,
        "gyro_rms_mrad_s": gyro_rms,
        "peak_jerk_centi_mps3": jerk,
        "mean_accel_z_mg": az_mg,
        "window_samples": samples,
    }


def decode_calibration(payload: bytes):
    # stasys_cal_data_t (packed): 10 × int16 then 3 × uint8 = 23 bytes.
    fields = struct.unpack("<10hBBB", payload[:23])
    names = (
        "accel_bias_x", "accel_bias_y", "accel_bias_z",
        "gyro_bias_x", "gyro_bias_y", "gyro_bias_z",
        "mag_offset_x", "mag_offset_y", "mag_offset_z",
        "temp_coeff",
        "mount_mode", "is_calibrated", "factory_calibrated",
    )
    return dict(zip(names, fields))


def command_set_mag_offset(x: int, y: int, z: int) -> bytes:
    return encode(CMD_SET_MAG_OFFSET, struct.pack("<hhh", x, y, z))
