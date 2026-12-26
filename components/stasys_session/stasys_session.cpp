#include "stasys_session.h"

#include <atomic>
#include "esp_timer.h"
#include "shot_detector.h"

// The command callback owns the summary. The sensor task reads only the flag.
static std::atomic<bool> s_streaming{false};
static stasys_session_summary_t s_summary;
static int64_t s_started_us;
static uint16_t s_initial_count;

void stasys_session_init(void)
{
    s_streaming = false;
    s_summary = {};
}

bool stasys_session_is_streaming(void)
{
    return s_streaming;
}

const stasys_session_summary_t *stasys_session_summary(void)
{
    return &s_summary;
}

bool stasys_session_start(uint32_t session_id, uint8_t battery_percent)
{
    if (s_streaming) return false;
    s_started_us = esp_timer_get_time();
    s_initial_count = staysys_shot_detector_shot_count();
    s_summary = {};
    s_summary.session_id = session_id;
    s_summary.start_time_us = (uint32_t)s_started_us;
    s_summary.battery_start = battery_percent;
    s_summary.battery_end = battery_percent;
    s_streaming = true;
    return true;
}

bool stasys_session_stop(uint8_t battery_end, stasys_session_summary_t *out_summary)
{
    if (!s_streaming) return false;
    s_streaming = false;
    const uint16_t end_count = staysys_shot_detector_shot_count();
    // Preserve the 16-bit wire count across a wrap of the running counter.
    s_summary.shot_count = (uint16_t)(end_count - s_initial_count);
    s_summary.duration_ms = (uint32_t)((esp_timer_get_time() - s_started_us) / 1000);
    s_summary.battery_end = battery_end;
    if (out_summary != nullptr) *out_summary = s_summary;
    return true;
}
