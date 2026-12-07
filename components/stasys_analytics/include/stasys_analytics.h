#pragma once

#include <stdint.h>
#include "stasys_proto.h"

#define STASYS_ANALYTICS_RING_SIZE 250u

#ifdef __cplusplus
extern "C" {
#endif

void stasys_analytics_init(void);
void stasys_analytics_push_imu(const int16_t accel[3], const int16_t gyro[3]);

bool stasys_analytics_build_for_shot(uint32_t timestamp_us, uint16_t shot_number,
                                     stasys_pkt_shot_analytics_t *out);

#ifdef __cplusplus
}
#endif
