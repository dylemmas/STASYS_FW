#include <cassert>
#include <cstring>
#include "esp_timer.h"
#include "stasys_proto.h"
#include "stasys_session.h"
#include "shot_detector.h"

// Only the clock and the detector's running count are simulated.
static int64_t now_us;
static uint16_t lifetime_count;
int64_t esp_timer_get_time(void) { return now_us; }
uint16_t staysys_shot_detector_shot_count(void) { return lifetime_count; }

static void check_counts()
{
    stasys_session_init();
    stasys_session_summary_t result{};
    assert(!stasys_session_stop(99, &result));
    lifetime_count = 5;
    assert(stasys_session_start(42, 90));
    assert(!stasys_session_start(43, 90));
    lifetime_count += 3;
    assert(stasys_session_stop(89, &result));
    assert(result.session_id == 42 && result.shot_count == 3);
    assert(result.battery_start == 90 && result.battery_end == 89);
    assert(stasys_session_start(43, 89));
    assert(stasys_session_stop(88, &result) && result.shot_count == 0);
    lifetime_count = 65534;
    assert(stasys_session_start(44, 88));
    lifetime_count = 1;
    assert(stasys_session_stop(87, &result) && result.shot_count == 3);
}

static void check_duration()
{
    stasys_session_init();
    now_us = 123456;
    assert(stasys_session_start(7, 96));
    now_us += 5400000000LL; // 90 minutes
    stasys_session_summary_t result{};
    assert(stasys_session_stop(90, &result));
    assert(result.start_time_us == 123456 && result.duration_ms == 5400000);
}

static void check_frames()
{
    uint8_t payload[64];
    for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = i;
    uint8_t frame[7 + sizeof(payload)];
    assert(sizeof(stasys_tx_item_t::data) >= sizeof(frame));
    assert(stasys_encode_packet(3, nullptr, 1, frame) == 0);
    assert(stasys_encode_packet(3, payload, 65, frame) == 0);
    const uint8_t info[] = {0xaa, 0x55, 0x03, 0x00, 0x00, 0xcc, 0x95};
    assert(stasys_encode_packet(3, nullptr, 0, frame) == sizeof(info));
    assert(memcmp(frame, info, sizeof(info)) == 0);
    stasys_decoder_init();
    stasys_decoded_packet_t decoded{};
    for (unsigned len = 0; len <= sizeof(payload); ++len) {
        unsigned n = stasys_encode_packet(3, len ? payload : nullptr, len, frame);
        assert(n == 7 + len);
        for (unsigned i = 0; i < n; ++i)
            assert(stasys_decode_byte(frame[i], &decoded) == (i == n - 1));
        assert(decoded.type == 3 && decoded.payload_len == len);
        assert(memcmp(decoded.payload, payload, len) == 0);
        frame[n - 1] ^= 1;
        for (unsigned i = 0; i < n; ++i) assert(!stasys_decode_byte(frame[i], &decoded));
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    if (strcmp(argv[1], "counts") == 0) check_counts();
    else if (strcmp(argv[1], "duration") == 0) check_duration();
    else if (strcmp(argv[1], "frames") == 0) check_frames();
    else return 1;
    return 0;
}
