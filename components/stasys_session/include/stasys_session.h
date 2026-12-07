#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "shot_detector.h"

#define STAYSYS_SESSION_MAX_SHOTS 64

typedef enum {
    STAYSYS_SESSION_IDLE = 0,
    STAYSYS_SESSION_STREAMING,
} stasys_session_state_t;

typedef struct {
    uint32_t session_id;
    uint32_t start_time_us;
    uint32_t duration_ms;
    uint16_t shot_count;
    uint8_t  battery_start;
    uint8_t  battery_end;
} stasys_session_summary_t;

#ifdef __cplusplus
extern "C" {
#endif

void stasys_session_init(void);
stasys_session_state_t stasys_session_get_state(void);
bool stasys_session_start(uint32_t session_id, uint8_t battery_percent);
bool stasys_session_stop(uint8_t battery_end, stasys_session_summary_t *out_summary);
bool stasys_session_is_streaming(void);
const stasys_session_summary_t *stasys_session_summary(void);
void stasys_session_add_shot(const staysys_shot_event_t *event);

#ifdef __cplusplus
}
#endif
