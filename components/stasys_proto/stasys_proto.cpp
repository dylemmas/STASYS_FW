#include "stasys_proto.h"

#include <string.h>

typedef enum {
    DEC_WAIT_SYNC0,
    DEC_WAIT_SYNC1,
    DEC_READ_TYPE,
    DEC_READ_LEN_LO,
    DEC_READ_LEN_HI,
    DEC_READ_PAYLOAD,
    DEC_READ_CRC_LO,
    DEC_READ_CRC_HI,
    DEC_PACKET_READY,
} decoder_state_t;

typedef struct {
    decoder_state_t state;
    uint16_t payload_len;
    uint16_t payload_idx;
    uint8_t type;
    uint8_t payload[STAYSYS_MAX_PAYLOAD_SIZE];
    uint16_t crc_received;
} decoder_t;

static decoder_t s_decoder;

uint16_t stasys_crc16_ccitt(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xffff;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t j = 0; j < 8; j++) {
            if (crc & 0x8000) {
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

uint16_t stasys_encode_packet(uint8_t type, const void *payload, uint16_t len, uint8_t *out_buffer)
{
    if (out_buffer == NULL || len > STAYSYS_MAX_PAYLOAD_SIZE) {
        return 0;
    }
    uint16_t idx = 0;
    out_buffer[idx++] = STAYSYS_SYNC_BYTE_0;
    out_buffer[idx++] = STAYSYS_SYNC_BYTE_1;
    out_buffer[idx++] = type;
    out_buffer[idx++] = (uint8_t)(len & 0xff);
    out_buffer[idx++] = (uint8_t)((len >> 8) & 0xff);
    if (payload != NULL && len > 0) {
        memcpy(&out_buffer[idx], payload, len);
        idx += len;
    }
    uint16_t crc = stasys_crc16_ccitt(&out_buffer[2], (uint16_t)(3 + len));
    out_buffer[idx++] = (uint8_t)(crc & 0xff);
    out_buffer[idx++] = (uint8_t)((crc >> 8) & 0xff);
    return idx;
}

void stasys_decoder_init(void)
{
    memset(&s_decoder, 0, sizeof(s_decoder));
    s_decoder.state = DEC_WAIT_SYNC0;
}

static bool consume_ready(stasys_decoded_packet_t *out_pkt)
{
    uint8_t header[3 + STAYSYS_MAX_PAYLOAD_SIZE];
    header[0] = s_decoder.type;
    header[1] = (uint8_t)(s_decoder.payload_len & 0xff);
    header[2] = (uint8_t)((s_decoder.payload_len >> 8) & 0xff);
    memcpy(&header[3], s_decoder.payload, s_decoder.payload_len);
    uint16_t crc_check = stasys_crc16_ccitt(header, (uint16_t)(3 + s_decoder.payload_len));
    s_decoder.state = DEC_WAIT_SYNC0;
    if (crc_check != s_decoder.crc_received) {
        return false;
    }
    out_pkt->type = s_decoder.type;
    out_pkt->payload_len = s_decoder.payload_len;
    memcpy(out_pkt->payload, s_decoder.payload, s_decoder.payload_len);
    return true;
}

bool stasys_decode_byte(uint8_t byte, stasys_decoded_packet_t *out_pkt)
{
    if (out_pkt == NULL) {
        return false;
    }
    switch (s_decoder.state) {
    case DEC_WAIT_SYNC0:
        if (byte == STAYSYS_SYNC_BYTE_0) {
            s_decoder.state = DEC_WAIT_SYNC1;
        }
        break;
    case DEC_WAIT_SYNC1:
        if (byte == STAYSYS_SYNC_BYTE_1) {
            s_decoder.state = DEC_READ_TYPE;
        } else if (byte != STAYSYS_SYNC_BYTE_0) {
            s_decoder.state = DEC_WAIT_SYNC0;
        }
        break;
    case DEC_READ_TYPE:
        s_decoder.type = byte;
        s_decoder.state = DEC_READ_LEN_LO;
        break;
    case DEC_READ_LEN_LO:
        s_decoder.payload_len = byte;
        s_decoder.state = DEC_READ_LEN_HI;
        break;
    case DEC_READ_LEN_HI:
        s_decoder.payload_len |= (uint16_t)byte << 8;
        if (s_decoder.payload_len > STAYSYS_MAX_PAYLOAD_SIZE) {
            s_decoder.state = DEC_WAIT_SYNC0;
            break;
        }
        s_decoder.payload_idx = 0;
        s_decoder.state = (s_decoder.payload_len == 0) ? DEC_READ_CRC_LO : DEC_READ_PAYLOAD;
        break;
    case DEC_READ_PAYLOAD:
        s_decoder.payload[s_decoder.payload_idx++] = byte;
        if (s_decoder.payload_idx >= s_decoder.payload_len) {
            s_decoder.state = DEC_READ_CRC_LO;
        }
        break;
    case DEC_READ_CRC_LO:
        s_decoder.crc_received = byte;
        s_decoder.state = DEC_READ_CRC_HI;
        break;
    case DEC_READ_CRC_HI:
        s_decoder.crc_received |= (uint16_t)byte << 8;
        s_decoder.state = DEC_PACKET_READY;
        break;
    default:
        break;
    }
    if (s_decoder.state == DEC_PACKET_READY) {
        return consume_ready(out_pkt);
    }
    return false;
}
