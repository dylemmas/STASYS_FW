#pragma once

// Minimal desktop adapters for the ESP-IDF services used by calibration
// and the command dispatcher. The firmware's algorithm is compiled unchanged.
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

using esp_err_t = int;
constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NVS_NOT_FOUND = 2, ESP_ERR_INVALID_SIZE = 3;
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define pdMS_TO_TICKS(t) (t)
constexpr unsigned portMAX_DELAY = 0xffffffffu;
constexpr int pdTRUE = 1, pdPASS = 1;
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
inline void portENTER_CRITICAL(portMUX_TYPE *m) { assert(*m == 0); *m = 1; }
inline void portEXIT_CRITICAL(portMUX_TYPE *m) { assert(*m == 1); *m = 0; }

using i2c_master_bus_handle_t = void *;
using i2c_master_dev_handle_t = void *;
using adc_oneshot_unit_handle_t = void *;
using adc_channel_t = int;

using Bytes = std::vector<uint8_t>;
struct Queue {
    size_t capacity, item_size;
    std::deque<Bytes> items;
};
using QueueHandle_t = Queue *;
inline std::deque<Queue> queues;
inline QueueHandle_t xQueueCreate(size_t n, size_t size)
{
    queues.push_back(Queue{n, size, {}});
    return &queues.back();
}
inline void vQueueDelete(QueueHandle_t) {}
inline int xQueueSend(QueueHandle_t q, const void *p, unsigned)
{
    if (q->items.size() == q->capacity) return 0;
    const auto *b = static_cast<const uint8_t *>(p);
    q->items.emplace_back(b, b + q->item_size);
    return pdTRUE;
}
inline int xQueueSendToFront(QueueHandle_t q, const void *p, unsigned)
{
    if (q->items.size() == q->capacity) return 0;
    const auto *b = static_cast<const uint8_t *>(p);
    q->items.emplace_front(b, b + q->item_size);
    return pdTRUE;
}
struct WorkerIdle {};
inline int xQueueReceive(QueueHandle_t q, void *p, unsigned wait)
{
    if (q->items.empty()) {
        if (wait == portMAX_DELAY) throw WorkerIdle{};
        return 0;
    }
    memcpy(p, q->items.front().data(), q->item_size);
    q->items.pop_front();
    return pdTRUE;
}
inline void (*worker)(void *);
inline int xTaskCreatePinnedToCore(void (*fn)(void *), const char *, unsigned,
                                  void *, int, void *, int)
{
    worker = fn;
    return pdPASS;
}
inline unsigned elapsed_ticks;
inline void (*on_delay)(unsigned);
inline void vTaskDelay(unsigned ticks)
{
    elapsed_ticks += ticks;
    if (on_delay) on_delay(ticks);
}
inline uint32_t esp_get_free_heap_size() { return 20000; }

using nvs_handle_t = int;
constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
inline std::map<std::string, int> legacy;
inline Bytes stored, pending;
inline unsigned save_calls;
inline bool fail_save, fail_commit;
inline int nvs_open(const char *, int, nvs_handle_t *h) { *h = 1; return ESP_OK; }
inline void nvs_close(nvs_handle_t) { pending.clear(); }
inline int nvs_get_i16(nvs_handle_t, const char *key, int16_t *out)
{
    if (!legacy.count(key)) return ESP_ERR_NVS_NOT_FOUND;
    *out = (int16_t)legacy.at(key);
    return ESP_OK;
}
inline int nvs_get_u8(nvs_handle_t, const char *key, uint8_t *out)
{
    if (!legacy.count(key)) return ESP_ERR_NVS_NOT_FOUND;
    *out = (uint8_t)legacy.at(key);
    return ESP_OK;
}
inline int nvs_get_blob(nvs_handle_t, const char *, void *out, size_t *len)
{
    if (stored.empty()) return ESP_ERR_NVS_NOT_FOUND;
    if (*len < stored.size()) return ESP_ERR_INVALID_SIZE;
    *len = stored.size();
    memcpy(out, stored.data(), *len);
    return ESP_OK;
}
inline int nvs_set_blob(nvs_handle_t, const char *, const void *data, size_t len)
{
    ++save_calls;
    if (fail_save) return ESP_FAIL;
    const auto *b = static_cast<const uint8_t *>(data);
    pending.assign(b, b + len);
    return ESP_OK;
}
inline int nvs_commit(nvs_handle_t)
{
    if (fail_commit) return ESP_FAIL;
    stored = pending;
    return ESP_OK;
}
