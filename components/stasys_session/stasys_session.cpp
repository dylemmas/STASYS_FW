#include "stasys_session.h"

#include <string.h>
#include "esp_timer.h"

static stasys_session_state_t s_state = STAYSYS_SESSION_IDLE;
static stasys_session_summary_t s_summary;
static uint32_t s_started_us;

void stasys_session_init(void)
{
    memset(&s_summary, 0, sizeof(s_summary));
    s_state = STAYSYS_SESSION_IDLE;
}

stasys_session_state_t stasys_session_get_state(void)
{
    return s_state;
}

bool stasys_session_is_streaming(void)
{
    return s_state == STAYSYS_SESSION_STREAMING;
}

const stasys_session_summary_t *stasys_session_summary(void)
{
    return &s_summary;
}

bool stasys_session_start(uint32_t session_id, uint8_t battery_percent)
{
    if (s_state == STAYSYS_SESSION_STREAMING) {
        return false;
    }
    s_started_us = (uint32_t)esp_timer_get_time();
    memset(&s_summary, 0, sizeof(s_summary));
    s_summary.session_id = session_id;
    s_summary.start_time_us = s_started_us;
    s_summary.battery_start = battery_percent;
    s_summary.battery_end = battery_percent;
    s_state = STAYSYS_SESSION_STREAMING;
    return true;
}

bool stasys_session_stop(uint8_t battery_end, stasys_session_summary_t *out_summary)
{
    if (s_state != STAYSYS_SESSION_STREAMING) {
        return false;
    }
    uint32_t end_us = (uint32_t)esp_timer_get_time();
    s_summary.duration_ms = (end_us - s_started_us) / 1000u;
    s_summary.battery_end = battery_end;
    s_summary.shot_count = staysys_shot_detector_shot_count();
    s_state = STAYSYS_SESSION_IDLE;
    if (out_summary != NULL) {
        *out_summary = s_summary;
    }
    return true;
}

void stasys_session_add_shot(const staysys_shot_event_t *event)
{
    if (event == NULL || s_state != STAYSYS_SESSION_STREAMING) {
        return;
    }
    (void)event;
}
