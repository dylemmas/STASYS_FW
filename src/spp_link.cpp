#include "spp_link.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_spp_api.h"
#include "esp_bt_device.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "stasys_cmd.h"

static const char *TAG = "stasys";

// One mutex protects the handle, handshake, congestion and SPP writes.
// Dispatch commands outside the lock so NVS work cannot stall the link.
static SemaphoreHandle_t link_mutex;
static uint32_t spp_handle;
static bool spp_congested;

/* Public development fixture. Provision production credentials separately. */
static const uint8_t STASYS_AUTH_SALT[STASYS_AUTH_SALT_SIZE] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
};

enum class spp_auth_state : uint8_t {
    DISCONNECTED,
    WAITING_FOR_PROOF,
    AUTHENTICATED,
};

static spp_auth_state auth_state = spp_auth_state::DISCONNECTED;
static uint8_t auth_nonce[STASYS_AUTH_NONCE_SIZE];
static uint8_t auth_bt_mac[6];
static char auth_rx[STASYS_AUTH_MAX_LINE];
static size_t auth_rx_len;
static uint8_t auth_attempts;
static int64_t auth_deadline_us;
static uint8_t device_key_derived[STASYS_AUTH_PROOF_SIZE];

static int device_key_provider(const uint8_t **key, size_t *key_len, void *)
{
    if (staysys_auth_derive_key(STASYS_AUTH_SALT, sizeof(STASYS_AUTH_SALT),
                                auth_bt_mac, sizeof(auth_bt_mac),
                                device_key_derived) != 0) {
        return -1;
    }
    *key = device_key_derived;
    *key_len = STASYS_AUTH_PROOF_SIZE;
    return 0;
}

static void reset_link()
{
    spp_handle = 0;
    spp_congested = false;
    auth_state = spp_auth_state::DISCONNECTED;
    auth_rx_len = 0;
    auth_attempts = 0;
    auth_deadline_us = 0;
    staysys_secure_zero(auth_rx, sizeof(auth_rx));
    staysys_secure_zero(auth_nonce, sizeof(auth_nonce));
    staysys_secure_zero(auth_bt_mac, sizeof(auth_bt_mac));
    staysys_secure_zero(device_key_derived, sizeof(device_key_derived));
}

static void disconnect_link()
{
    const uint32_t handle = spp_handle;
    reset_link();
    esp_spp_disconnect(handle);
}

static bool can_send()
{
    return auth_state == spp_auth_state::AUTHENTICATED && !spp_congested;
}

static bool write_or_disconnect(const uint8_t *data, size_t length)
{
    if (esp_spp_write(spp_handle, (int)length, const_cast<uint8_t *>(data)) == ESP_OK) {
        return true;
    }
    disconnect_link();
    return false;
}

static bool expire_handshake()
{
    if (auth_state != spp_auth_state::WAITING_FOR_PROOF ||
        esp_timer_get_time() < auth_deadline_us) return false;
    ESP_LOGW(TAG, "auth handshake timed out");
    disconnect_link();
    return true;
}

static bool hex_nibble(char c, uint8_t *out)
{
    if (c >= '0' && c <= '9') {
        *out = (uint8_t)(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        *out = (uint8_t)(c - 'a' + 10);
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        *out = (uint8_t)(c - 'A' + 10);
        return true;
    }
    return false;
}

static bool decode_hex(const char *hex, size_t hex_len, uint8_t *out, size_t out_len)
{
    if (hex_len != out_len * 2) return false;
    for (size_t i = 0; i < out_len; ++i) {
        uint8_t hi = 0;
        uint8_t lo = 0;
        if (!hex_nibble(hex[i * 2], &hi) || !hex_nibble(hex[i * 2 + 1], &lo)) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void auth_fail_attempt()
{
    auth_rx_len = 0;
    if (++auth_attempts >= STASYS_AUTH_MAX_ATTEMPTS) {
        ESP_LOGW(TAG, "auth failed %u times, disconnecting", (unsigned)auth_attempts);
        disconnect_link();
        return;
    }
    static const uint8_t fail_line[] = "FAIL\n";
    write_or_disconnect(fail_line, sizeof(fail_line) - 1);
}

static bool valid_proof()
{
    const char proof_prefix[] = "PROOF ";
    const size_t prefix_len = sizeof(proof_prefix) - 1;
    if (auth_rx_len != prefix_len + STASYS_AUTH_PROOF_HEX_SIZE ||
        memcmp(auth_rx, proof_prefix, prefix_len) != 0) {
        return false;
    }

    uint8_t received[STASYS_AUTH_PROOF_SIZE];
    if (!decode_hex(auth_rx + prefix_len, STASYS_AUTH_PROOF_HEX_SIZE,
                    received, sizeof(received))) {
        return false;
    }

    uint8_t transcript[STASYS_AUTH_TRANSCRIPT_SIZE];
    if (staysys_auth_build_transcript(auth_bt_mac, sizeof(auth_bt_mac),
                                      auth_nonce, sizeof(auth_nonce),
                                      transcript) != 0) {
        return false;
    }

    const uint8_t *device_key = nullptr;
    size_t device_key_len = 0;
    if (staysys_auth_get_key(&device_key, &device_key_len) != 0 ||
        device_key == nullptr || device_key_len != STASYS_AUTH_PROOF_SIZE) {
        return false;
    }

    uint8_t expected[STASYS_AUTH_PROOF_SIZE];
    if (staysys_auth_proof(device_key, device_key_len,
                           transcript, sizeof(transcript),
                           expected) != 0) {
        staysys_secure_zero(expected, sizeof(expected));
        return false;
    }

    bool ok = staysys_constant_time_equal(expected, received, sizeof(expected)) != 0;
    staysys_secure_zero(expected, sizeof(expected));
    staysys_secure_zero(received, sizeof(received));
    return ok;
}

static void spp_auth_feed(const uint8_t *data, size_t length)
{
    if (expire_handshake() || data == nullptr) return;
    for (size_t i = 0; i < length; ++i) {
        char c = (char)data[i];
        if (c == '\r') continue;
        if (c == '\n') {
            if (!valid_proof()) {
                auth_fail_attempt();
                return;
            }
            static const uint8_t ok_line[] = "OK\n";
            if (write_or_disconnect(ok_line, sizeof(ok_line) - 1)) {
                auth_state = spp_auth_state::AUTHENTICATED;
                staysys_secure_zero(auth_rx, sizeof(auth_rx));
                staysys_secure_zero(device_key_derived, sizeof(device_key_derived));
                ESP_LOGI(TAG, "auth handshake succeeded");
            }
            return; // The client waits for OK before sending commands.
        }
        if (auth_rx_len >= sizeof(auth_rx)) {
            auth_fail_attempt();
            return;
        }
        auth_rx[auth_rx_len++] = c;
    }
}

static void encode_hex(const uint8_t *input, size_t size, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        *out++ = digits[input[i] >> 4];
        *out++ = digits[input[i] & 0x0f];
    }
    *out = '\0';
}

static void open_link(uint32_t handle)
{
    spp_handle = handle;
    stasys_decoder_init();
    esp_read_mac(auth_bt_mac, ESP_MAC_BT);
    esp_fill_random(auth_nonce, sizeof(auth_nonce));
    auth_deadline_us = esp_timer_get_time() + (int64_t)STASYS_AUTH_TIMEOUT_MS * 1000;
    auth_state = spp_auth_state::WAITING_FOR_PROOF;

    static const char ready[] = "READY v=3\n";
    char auth_line[STASYS_AUTH_MAX_LINE];
    char nonce_hex[2 * sizeof(auth_nonce) + 1];
    char mac_hex[2 * sizeof(auth_bt_mac) + 1];
    encode_hex(auth_nonce, sizeof(auth_nonce), nonce_hex);
    encode_hex(auth_bt_mac, sizeof(auth_bt_mac), mac_hex);
    int auth_len = snprintf(auth_line, sizeof(auth_line), "AUTH %s %s\n", nonce_hex, mac_hex);
    if (auth_len <= 0 || (size_t)auth_len >= sizeof(auth_line)) {
        disconnect_link();
        return;
    }
    if (write_or_disconnect(reinterpret_cast<const uint8_t *>(ready), sizeof(ready) - 1) &&
        write_or_disconnect(reinterpret_cast<const uint8_t *>(auth_line), (size_t)auth_len)) {
        ESP_LOGI(TAG, "auth challenge sent");
    }
}

static void spp_callback(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    bool command_data = false;
    xSemaphoreTake(link_mutex, portMAX_DELAY);
    switch (event) {
    case ESP_SPP_INIT_EVT:
        /* Answer inquiry only now that Bluedroid is enabled: Windows discovery
         * runs a BR/EDR inquiry and cannot see a NON_DISCOVERABLE device. */
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
        esp_spp_start_srv(ESP_SPP_SEC_NONE, ESP_SPP_ROLE_SLAVE, 0, "STASYS");
        break;
    case ESP_SPP_SRV_OPEN_EVT:
        if (param->srv_open.status != ESP_SPP_SUCCESS || param->srv_open.handle == 0 || spp_handle != 0) {
            esp_spp_disconnect(param->srv_open.handle);
        } else {
            open_link(param->srv_open.handle);
        }
        break;
    case ESP_SPP_DATA_IND_EVT:
        if (param->data_ind.status != ESP_SPP_SUCCESS || param->data_ind.handle != spp_handle) break;
        if (auth_state == spp_auth_state::WAITING_FOR_PROOF) {
            spp_auth_feed(param->data_ind.data, param->data_ind.len);
        } else if (auth_state == spp_auth_state::AUTHENTICATED) {
            command_data = true;
        }
        break;
    case ESP_SPP_CONG_EVT:
        if (param->cong.handle == spp_handle) spp_congested = param->cong.cong;
        break;
    case ESP_SPP_CLOSE_EVT:
        if (param->close.handle == spp_handle) reset_link();
        break;
    default:
        break;
    }
    xSemaphoreGive(link_mutex);
    if (command_data) stasys_cmd_feed_rx(param->data_ind.data, param->data_ind.len);
}

/* Legacy (pre-SSP) pairing has no place in the Just Works policy: the device
 * has no display or keyboard, so accepting a peer-chosen or fixed PIN would
 * add a credential path the device cannot justify. Reject and let the
 * peer fail cleanly instead of hanging on an unanswered PIN request. */
static void gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT: {
        const char *status = param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS ? "success" : "failed";
        ESP_LOGI(TAG, "pairing %s status:%d dev:\"%s\"",
                 status,
                 (int)param->auth_cmpl.stat,
                 (const char *)param->auth_cmpl.device_name);
        break;
    }
    case ESP_BT_GAP_CFM_REQ_EVT:
        ESP_LOGI(TAG, "SSP confirm requested, accepting (num:%06u)", (unsigned)param->cfm_req.num_val);
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        break;
    case ESP_BT_GAP_PIN_REQ_EVT:
        ESP_LOGW(TAG, "legacy PIN pairing requested, rejecting (policy: Just Works only)");
        {
            esp_bt_pin_code_t rejected_code = {0};
            esp_bt_gap_pin_reply(param->pin_req.bda, false, 0, rejected_code);
        }
        break;
    case ESP_BT_GAP_KEY_REQ_EVT:
        ESP_LOGI(TAG, "pairing passkey requested by peer (no input available)");
        break;
    default:
        ESP_LOGD(TAG, "GAP event %d", (int)event);
        break;
    }
}

static bool send_legacy(const uint8_t *packet, size_t len)
{
    if (xSemaphoreTake(link_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    const bool sent = can_send() && write_or_disconnect(packet, len);
    xSemaphoreGive(link_mutex);
    return sent;
}

void spp_link_send_telemetry(const staysys_packet_payload_t &payload)
{
    if (!stasys_cmd_legacy_stream_enabled()) return;
    uint8_t packet[STASYS_PACKET_SIZE];
    if (staysys_packet_serialize(&payload, packet) == sizeof(packet)) {
        send_legacy(packet, sizeof(packet));
    }
}

void spp_link_send_shot(const staysys_shot_event_t &event)
{
    if (!stasys_cmd_legacy_stream_enabled()) return;
    uint8_t packet[STASYS_SHOT_PACKET_SIZE];
    if (staysys_shot_packet_serialize(&event, packet) == sizeof(packet) &&
        send_legacy(packet, sizeof(packet))) {
        ESP_LOGI(TAG, "SHOT n=%u piezo=%u ts=%lu",
                 (unsigned)event.shot_number, (unsigned)event.piezo_peak,
                 (unsigned long)event.timestamp_us);
    }
}

// A failed queued write is retried by the command queue.
static bool write_queued(uint32_t handle, const uint8_t *data, size_t length)
{
    if (xSemaphoreTake(link_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    const bool sent = handle == spp_handle && can_send() &&
        esp_spp_write(handle, (int)length, const_cast<uint8_t *>(data)) == ESP_OK;
    xSemaphoreGive(link_mutex);
    return sent;
}

static void spp_tx_task(void *)
{
    while (true) {
        xSemaphoreTake(link_mutex, portMAX_DELAY);
        expire_handshake();
        const uint32_t handle = can_send() ? spp_handle : 0;
        xSemaphoreGive(link_mutex);
        if (handle) stasys_cmd_tx_dequeue_and_write(handle, write_queued);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void spp_link_start()
{
    link_mutex = xSemaphoreCreateMutex();
    if (link_mutex == nullptr) abort();
    staysys_auth_set_key_provider(device_key_provider, nullptr);
    esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&config));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT));
    ESP_ERROR_CHECK(esp_bluedroid_init());
    ESP_ERROR_CHECK(esp_bluedroid_enable());
    /* Bluedroid drops pairing events (confirm/PIN/auth complete) unless a GAP
     * callback is registered. Register it before starting the SPP server. */
    ESP_ERROR_CHECK(esp_bt_gap_register_callback(gap_callback));
    esp_bt_sp_param_t param_type = ESP_BT_SP_IOCAP_MODE;
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    ESP_ERROR_CHECK(esp_bt_gap_set_security_param(param_type, &iocap, sizeof(iocap)));
    ESP_ERROR_CHECK(esp_spp_register_callback(spp_callback));
    esp_spp_cfg_t spp_cfg = {
        .mode = ESP_SPP_MODE_CB,
        .enable_l2cap_ertm = false,
        .tx_buffer_size = 0,
    };
    ESP_ERROR_CHECK(esp_spp_enhanced_init(&spp_cfg));

    uint64_t mac = 0;
    esp_read_mac((uint8_t *)&mac, ESP_MAC_BT);
    char name[24];
    snprintf(name, sizeof(name), "STASYS-%04X", (uint16_t)(mac >> 32));
    ESP_ERROR_CHECK(esp_bt_dev_set_device_name(name));
    if (xTaskCreatePinnedToCore(spp_tx_task, "spp_tx", 3072, NULL, 1, NULL, 0) != pdPASS) abort();
}
