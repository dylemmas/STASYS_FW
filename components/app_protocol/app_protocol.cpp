#include "app_protocol.h"

#include <string.h>

static void put_u16_le(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)(value >> 8);
}

static void put_u32_le(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value & 0xffu);
    out[1] = (uint8_t)((value >> 8) & 0xffu);
    out[2] = (uint8_t)((value >> 16) & 0xffu);
    out[3] = (uint8_t)(value >> 24);
}

static void put_i16_le(uint8_t *out, int16_t value)
{
    put_u16_le(out, (uint16_t)value);
}

static void put_f32_le(uint8_t *out, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    out[0] = (uint8_t)(bits & 0xffu);
    out[1] = (uint8_t)((bits >> 8) & 0xffu);
    out[2] = (uint8_t)((bits >> 16) & 0xffu);
    out[3] = (uint8_t)(bits >> 24);
}

size_t staysys_packet_serialize(const staysys_packet_payload_t *payload,
                                uint8_t output[STASYS_PACKET_SIZE])
{
    if (payload == NULL || output == NULL) return 0;
    output[0] = STASYS_PACKET_HEADER_0;
    output[1] = STASYS_PACKET_HEADER_1;
    put_f32_le(&output[2], payload->ax);
    put_f32_le(&output[6], payload->ay);
    put_f32_le(&output[10], payload->az);
    put_f32_le(&output[14], payload->gx);
    put_f32_le(&output[18], payload->gy);
    put_f32_le(&output[22], payload->gz);
    put_i16_le(&output[26], payload->mag_x);
    put_i16_le(&output[28], payload->mag_y);
    put_i16_le(&output[30], payload->mag_z);
    put_u16_le(&output[32], payload->piezo);
    output[34] = payload->battery;
    output[35] = 0;
    for (size_t i = 2; i < 35; ++i) output[35] ^= output[i];
    return STASYS_PACKET_SIZE;
}

size_t staysys_shot_packet_serialize(const staysys_shot_event_t *event,
                                     uint8_t output[STASYS_SHOT_PACKET_SIZE])
{
    if (event == NULL || output == NULL) return 0;
    output[0] = STASYS_SHOT_PACKET_HEADER_0;
    output[1] = STASYS_SHOT_PACKET_HEADER_1;
    put_u32_le(&output[2], event->timestamp_us);
    put_u16_le(&output[6], event->shot_number);
    put_u16_le(&output[8], event->piezo_peak);
    put_i16_le(&output[10], event->accel_peak_x);
    put_i16_le(&output[12], event->accel_peak_y);
    put_i16_le(&output[14], event->accel_peak_z);
    put_i16_le(&output[16], event->gyro_peak_x);
    put_i16_le(&output[18], event->gyro_peak_y);
    put_i16_le(&output[20], event->gyro_peak_z);
    put_i16_le(&output[22], event->mag_x);
    put_i16_le(&output[24], event->mag_y);
    put_i16_le(&output[26], event->mag_z);
    output[28] = (uint8_t)event->recoil_axis;
    output[29] = (uint8_t)(event->recoil_sign == 0 ? 1 : event->recoil_sign);
    output[30] = 0;
    for (size_t i = 2; i < 30; ++i) output[30] ^= output[i];
    return STASYS_SHOT_PACKET_SIZE;
}
