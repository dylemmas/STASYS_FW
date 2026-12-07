#pragma once

#include <stdint.h>
#include <stddef.h>
#include "shot_detector.h"

#define STASYS_PACKET_SIZE 36u
#define STASYS_PACKET_PAYLOAD_SIZE 33u
#define STASYS_PACKET_HEADER_0 0xAAu
#define STASYS_PACKET_HEADER_1 0xBBu

#define STASYS_SHOT_PACKET_HEADER_0 0xAAu
#define STASYS_SHOT_PACKET_HEADER_1 0xCCu
#define STASYS_SHOT_PACKET_SIZE 31u

typedef struct {
    float ax;
    float ay;
    float az;
    float gx;
    float gy;
    float gz;
    int16_t mag_x;
    int16_t mag_y;
    int16_t mag_z;
    uint16_t piezo;
    uint8_t battery;
} staysys_packet_payload_t;

#ifdef __cplusplus
static_assert(sizeof(float) == 4, "STASYS requires IEEE-754 float32");
extern "C" {
#endif

size_t staysys_packet_serialize(const staysys_packet_payload_t *payload,
                                uint8_t output[STASYS_PACKET_SIZE]);

size_t staysys_shot_packet_serialize(const staysys_shot_event_t *event,
                                     uint8_t output[STASYS_SHOT_PACKET_SIZE]);

#ifdef __cplusplus
}
#endif
