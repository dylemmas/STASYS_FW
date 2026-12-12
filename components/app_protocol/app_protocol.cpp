#include "app_protocol.h"

#include <string.h>

#include "mbedtls/md.h"

static const char STASYS_AUTH_DOMAIN[] = "STASYS-AUTH/v3";

static staysys_key_provider_t s_key_provider;
static void *s_key_provider_context;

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

size_t staysys_packet_v2_serialize(uint32_t packet_seq, uint32_t timestamp_us,
                                   const staysys_packet_payload_t *payload,
                                   uint8_t output[STASYS_PACKET_V2_SIZE])
{
    if (payload == NULL || output == NULL) return 0;
    output[0] = STASYS_PACKET_HEADER_0;
    output[1] = STASYS_PACKET_V2_HEADER_1;
    put_u32_le(&output[2], packet_seq);
    put_u32_le(&output[6], timestamp_us);
    put_f32_le(&output[10], payload->ax);
    put_f32_le(&output[14], payload->ay);
    put_f32_le(&output[18], payload->az);
    put_f32_le(&output[22], payload->gx);
    put_f32_le(&output[26], payload->gy);
    put_f32_le(&output[30], payload->gz);
    put_i16_le(&output[34], payload->mag_x);
    put_i16_le(&output[36], payload->mag_y);
    put_i16_le(&output[38], payload->mag_z);
    put_u16_le(&output[40], payload->piezo);
    output[42] = payload->battery;
    output[43] = 0;
    for (size_t i = 2; i < 43; ++i) output[43] ^= output[i];
    return STASYS_PACKET_V2_SIZE;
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

void staysys_auth_set_key_provider(staysys_key_provider_t provider, void *context)
{
    s_key_provider = provider;
    s_key_provider_context = context;
}

int staysys_auth_get_key(const uint8_t **key, size_t *key_len)
{
    if (key == NULL || key_len == NULL || s_key_provider == NULL) return -1;
    return s_key_provider(key, key_len, s_key_provider_context);
}

static int hmac_sha256(const uint8_t *key, size_t key_len,
                       const uint8_t *msg, size_t msg_len,
                       uint8_t output[STASYS_AUTH_PROOF_SIZE])
{
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (info == NULL) return -1;
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    int result = -1;
    if (mbedtls_md_setup(&ctx, info, 1) != 0) goto cleanup;
    if (mbedtls_md_hmac_starts(&ctx, key, key_len) != 0) goto cleanup;
    if (mbedtls_md_hmac_update(&ctx, msg, msg_len) != 0) goto cleanup;
    if (mbedtls_md_hmac_finish(&ctx, output) != 0) goto cleanup;
    result = 0;
cleanup:
    mbedtls_md_free(&ctx);
    if (result != 0) staysys_secure_zero(output, STASYS_AUTH_PROOF_SIZE);
    return result;
}

int staysys_auth_derive_key(const uint8_t *salt, size_t salt_len,
                            const uint8_t *identity, size_t identity_len,
                            uint8_t output[STASYS_AUTH_PROOF_SIZE])
{
    if (salt == NULL || identity == NULL || output == NULL) return -1;
    if (salt_len == 0 || identity_len == 0) return -1;
    return hmac_sha256(salt, salt_len, identity, identity_len, output);
}

int staysys_auth_build_transcript(const uint8_t *identity, size_t identity_len,
                                  const uint8_t *nonce, size_t nonce_len,
                                  uint8_t output[STASYS_AUTH_TRANSCRIPT_SIZE])
{
    if (identity == NULL || nonce == NULL || output == NULL) return -1;
    if (identity_len != 6u || nonce_len != STASYS_AUTH_NONCE_SIZE) return -1;
    memcpy(output, STASYS_AUTH_DOMAIN, 14u);
    memcpy(output + 14u, identity, 6u);
    memcpy(output + 20u, nonce, STASYS_AUTH_NONCE_SIZE);
    return 0;
}

int staysys_auth_proof(const uint8_t *key, size_t key_len,
                       const uint8_t *transcript, size_t transcript_len,
                       uint8_t output[STASYS_AUTH_PROOF_SIZE])
{
    if (key == NULL || transcript == NULL || output == NULL) return -1;
    if (key_len == 0 || transcript_len == 0) return -1;
    return hmac_sha256(key, key_len, transcript, transcript_len, output);
}

int staysys_constant_time_equal(const uint8_t *left, const uint8_t *right, size_t length)
{
    if (left == NULL || right == NULL) return 0;
    uint8_t diff = 0;
    for (size_t i = 0; i < length; ++i) diff |= (uint8_t)(left[i] ^ right[i]);
    return diff == 0;
}

void staysys_secure_zero(void *buffer, size_t length)
{
    volatile uint8_t *cursor = (volatile uint8_t *)buffer;
    while (length-- > 0) *cursor++ = 0;
}
