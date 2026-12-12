#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shot_detector.h"
#include "stasys_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

void stasys_cmd_init(void);
void stasys_cmd_set_mpu_whoami(uint8_t whoami);
void stasys_cmd_set_battery_percent(uint8_t percent);
void stasys_cmd_feed_rx(const uint8_t *data, size_t length);
bool stasys_cmd_tx_dequeue_and_write(uint32_t spp_handle,
                                     bool (*write_fn)(uint32_t, const uint8_t *, size_t));
bool stasys_cmd_legacy_stream_enabled(void);
bool stasys_cmd_telemetry_bb_enabled(void);
bool stasys_cmd_telemetry_bc_enabled(void);
void stasys_cmd_send_shot_framed(const staysys_shot_event_t *event);
void stasys_cmd_send_shot_analytics(const stasys_pkt_shot_analytics_t *analytics);

#ifdef __cplusplus
}
#endif
