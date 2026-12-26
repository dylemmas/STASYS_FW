#pragma once

#include "app_protocol.h"

// The link owns the SPP callbacks, handshake and framed TX task.
void spp_link_start();
void spp_link_send_telemetry(const staysys_packet_payload_t &payload);
void spp_link_send_shot(const staysys_shot_event_t &event);
