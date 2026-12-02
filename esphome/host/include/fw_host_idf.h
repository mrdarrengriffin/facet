// Facet virtual panel (#235): the ESP-IDF C API the firmware glue (firmware/fw_*.h) calls, stood in for
// on ESPHome's host platform (Linux). Threads + mutexes for FreeRTOS, malloc for heap_caps, an in-memory NVS, and
// no-ops / failures for the rest (OTA, partitions, Wi-Fi events, esp_http_client, esp_transport, httpd).
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <map>
#include <mutex>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <vector>
#include <random>
#include <unistd.h>
#include <malloc.h>

// ---- base types / errors
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_HTTP_EAGAIN 0x7007
#define ESP_ERR_NVS_NOT_FOUND 0x1102
inline const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : "ESP_FAIL (host stub)"; }
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#define RTC_NOINIT_ATTR
#define EXT_RAM_BSS_ATTR
#define CONFIG_HTTPD_MAX_URI_LEN 512

// ---- FreeRTOS: tasks = detached std::threads, semaphores/queues = mutex + condvar
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
typedef uint8_t StackType_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
#define portMAX_DELAY 0xffffffffu
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) ((TickType_t) (ms))
#define portNUM_PROCESSORS 2
#define configMAX_PRIORITIES 25
#define tskNO_AFFINITY 0x7fffffff
typedef void (*TaskFunction_t)(void *);
struct fw_host_task { std::mutex m; std::condition_variable cv; uint32_t notify = 0; };
typedef fw_host_task *TaskHandle_t;
inline thread_local fw_host_task *fw_host_self = nullptr;
inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *, uint32_t, void *arg, UBaseType_t, TaskHandle_t *out, BaseType_t) {
  auto *t = new fw_host_task();
  if (out) *out = t;
  std::thread([fn, arg, t] { fw_host_self = t; fn(arg); }).detach();
  return pdPASS;
}
inline BaseType_t xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *n, uint32_t s, void *a, UBaseType_t p, TaskHandle_t *o, BaseType_t c, uint32_t) {
  return xTaskCreatePinnedToCore(fn, n, s, a, p, o, c);
}
inline BaseType_t xTaskCreate(void (*fn)(void *), const char *n, uint32_t s, void *a, UBaseType_t p, TaskHandle_t *o) {
  return xTaskCreatePinnedToCore(fn, n, s, a, p, o, 0);
}
// a task deleting itself: the thread just ends (the callers return right after)
inline void vTaskDelete(TaskHandle_t) {}
inline void vTaskDeleteWithCaps(TaskHandle_t) {}
inline void vTaskDelay(TickType_t t) { std::this_thread::sleep_for(std::chrono::milliseconds(t)); }
inline TaskHandle_t xTaskGetCurrentTaskHandle() { return fw_host_self; }
inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 4096; }
inline BaseType_t xTaskNotifyGive(TaskHandle_t t) {
  if (!t) return pdFAIL;
  { std::lock_guard<std::mutex> l(t->m); t->notify++; }
  t->cv.notify_one();
  return pdPASS;
}
inline uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait) {
  fw_host_task *t = fw_host_self;
  if (!t) return 0;
  std::unique_lock<std::mutex> l(t->m);
  t->cv.wait_for(l, std::chrono::milliseconds(wait == portMAX_DELAY ? 86400000u : wait), [t] { return t->notify > 0; });
  uint32_t n = t->notify;
  if (n) t->notify = clear ? 0 : n - 1;
  return n;
}
struct fw_host_sem { std::mutex m; std::condition_variable cv; int count = 0; };
typedef fw_host_sem *SemaphoreHandle_t;
inline SemaphoreHandle_t xSemaphoreCreateBinary() { return new fw_host_sem(); }
inline SemaphoreHandle_t xSemaphoreCreateMutex() { auto *s = new fw_host_sem(); s->count = 1; return s; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait) {
  std::unique_lock<std::mutex> l(s->m);
  if (!s->cv.wait_for(l, std::chrono::milliseconds(wait == portMAX_DELAY ? 86400000u : wait), [s] { return s->count > 0; })) return pdFALSE;
  s->count--;
  return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t s) {
  { std::lock_guard<std::mutex> l(s->m); if (s->count >= 1) return pdFALSE; s->count++; }
  s->cv.notify_one();
  return pdTRUE;
}
inline void vSemaphoreDelete(SemaphoreHandle_t s) { delete s; }
struct fw_host_queue { std::mutex m; std::condition_variable cv; std::deque<std::vector<uint8_t>> q; size_t item, len; };
typedef fw_host_queue *QueueHandle_t;
inline QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t item) { auto *q = new fw_host_queue(); q->item = item; q->len = len; return q; }
inline BaseType_t xQueueSend(QueueHandle_t q, const void *p, TickType_t) {
  { std::lock_guard<std::mutex> l(q->m); if (q->q.size() >= q->len) return pdFAIL; q->q.emplace_back((const uint8_t *) p, (const uint8_t *) p + q->item); }
  q->cv.notify_one();
  return pdPASS;
}
inline BaseType_t xQueueReceive(QueueHandle_t q, void *p, TickType_t wait) {
  std::unique_lock<std::mutex> l(q->m);
  if (!q->cv.wait_for(l, std::chrono::milliseconds(wait == portMAX_DELAY ? 86400000u : wait), [q] { return !q->q.empty(); })) return pdFALSE;
  memcpy(p, q->q.front().data(), q->item);
  q->q.pop_front();
  return pdTRUE;
}
inline void vQueueDelete(QueueHandle_t q) { delete q; }
typedef std::recursive_mutex portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(m) (m)->lock()
#define portEXIT_CRITICAL(m) (m)->unlock()

// ---- heap: one heap, "PSRAM" = "internal" = the process's malloc; free sizes are a fixed large number
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_DMA (1 << 3)
#define MALLOC_CAP_SPIRAM (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_DEFAULT (1 << 12)
inline void *heap_caps_malloc(size_t n, uint32_t) { return malloc(n); }
inline void *heap_caps_calloc(size_t a, size_t n, uint32_t) { return calloc(a, n); }
inline void *heap_caps_realloc(void *p, size_t n, uint32_t) { return realloc(p, n); }
inline void *heap_caps_aligned_calloc(size_t al, size_t a, size_t n, uint32_t) { void *p = aligned_alloc(al, (a * n + al - 1) / al * al); if (p) memset(p, 0, a * n); return p; }
inline void heap_caps_free(void *p) { free(p); }
inline size_t heap_caps_get_allocated_size(void *p) { return malloc_usable_size(p); }
inline size_t heap_caps_get_free_size(uint32_t) { return 32u << 20; }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return 16u << 20; }
inline size_t heap_caps_get_minimum_free_size(uint32_t) { return 32u << 20; }
inline size_t heap_caps_get_total_size(uint32_t) { return 64u << 20; }
typedef struct { int x; } walker_heap_into_t;
typedef struct { void *ptr; size_t size; bool used; } walker_block_info_t;
inline bool heap_caps_walk(uint32_t, bool (*)(walker_heap_into_t, walker_block_info_t, void *), void *) { return false; }
typedef struct { size_t total_free_bytes, total_allocated_bytes, largest_free_block, minimum_free_bytes, allocated_blocks, free_blocks, total_blocks; } multi_heap_info_t;
inline void heap_caps_get_info(multi_heap_info_t *i, uint32_t) { memset(i, 0, sizeof *i); i->total_free_bytes = 32u << 20; i->largest_free_block = 16u << 20; }

// ---- time / random / system
inline int64_t esp_timer_get_time() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline uint32_t esp_random() { static std::mt19937 g{std::random_device{}()}; return g(); }
inline void esp_fill_random(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t *) b)[i] = (uint8_t) esp_random(); }
typedef enum { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT,
               ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_SDIO, ESP_RST_USB } esp_reset_reason_t;
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }

// ---- OTA / partitions: no flash, no app image (the editor files and OTA probation are panel-only)
typedef struct { uint32_t address, size; const char *label; } esp_partition_t;
typedef struct { uint32_t offset, size; } esp_partition_pos_t;
typedef struct { uint32_t start_addr, image_len; } esp_image_metadata_t;
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID, ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED, ESP_OTA_IMG_UNDEFINED } esp_ota_img_states_t;
inline const esp_partition_t *esp_ota_get_running_partition() { static esp_partition_t p{0x10000, 0x100000, "host"}; return &p; }
inline const esp_partition_t *esp_ota_get_boot_partition() { return esp_ota_get_running_partition(); }
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *s) { *s = ESP_OTA_IMG_VALID; return ESP_OK; }
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() { return ESP_OK; }
inline esp_err_t esp_partition_read(const esp_partition_t *, size_t, void *, size_t) { return ESP_FAIL; }
inline esp_err_t esp_image_get_metadata(const esp_partition_pos_t *, esp_image_metadata_t *) { return ESP_FAIL; }

// ---- NVS: in memory (lost at exit; ESPHome's own preferences persist in the host build's prefs file)
typedef uint32_t nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
inline std::map<std::string, std::map<std::string, std::string>> &fw_host_nvs() { static std::map<std::string, std::map<std::string, std::string>> m; return m; }
inline std::vector<std::string> &fw_host_nvs_ns() { static std::vector<std::string> v; return v; }
inline std::mutex &fw_host_nvs_mu() { static std::mutex m; return m; }
inline esp_err_t nvs_open(const char *ns, nvs_open_mode_t, nvs_handle_t *h) {
  std::lock_guard<std::mutex> l(fw_host_nvs_mu());
  auto &v = fw_host_nvs_ns();
  for (size_t i = 0; i < v.size(); i++) if (v[i] == ns) { *h = (nvs_handle_t) i; return ESP_OK; }
  v.push_back(ns);
  *h = (nvs_handle_t) v.size() - 1;
  return ESP_OK;
}
inline void nvs_close(nvs_handle_t) {}
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
inline esp_err_t fw_host_nvs_set(nvs_handle_t h, const char *k, const void *p, size_t n) {
  std::lock_guard<std::mutex> l(fw_host_nvs_mu());
  fw_host_nvs()[fw_host_nvs_ns()[h]][k] = std::string((const char *) p, n);
  return ESP_OK;
}
inline esp_err_t fw_host_nvs_get(nvs_handle_t h, const char *k, void *p, size_t *n) {
  std::lock_guard<std::mutex> l(fw_host_nvs_mu());
  auto &m = fw_host_nvs()[fw_host_nvs_ns()[h]];
  auto it = m.find(k);
  if (it == m.end()) return ESP_ERR_NVS_NOT_FOUND;
  if (!p) { *n = it->second.size(); return ESP_OK; }
  if (*n < it->second.size()) return ESP_FAIL;
  memcpy(p, it->second.data(), it->second.size());
  *n = it->second.size();
  return ESP_OK;
}
inline esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *v) { return fw_host_nvs_set(h, k, v, strlen(v) + 1); }
inline esp_err_t nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n) { return fw_host_nvs_get(h, k, v, n); }
inline esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { return fw_host_nvs_set(h, k, v, n); }
inline esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { return fw_host_nvs_get(h, k, v, n); }
inline esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) {
  std::lock_guard<std::mutex> l(fw_host_nvs_mu());
  return fw_host_nvs()[fw_host_nvs_ns()[h]].erase(k) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

// ---- Wi-Fi events: none on the host
typedef const char *esp_event_base_t;
inline esp_event_base_t WIFI_EVENT = "WIFI_EVENT";
enum { WIFI_EVENT_STA_DISCONNECTED = 5 };
typedef enum { WIFI_REASON_UNSPECIFIED = 1 } wifi_err_reason_t;
typedef struct { uint8_t ssid[33]; uint8_t ssid_len; uint8_t bssid[6]; uint8_t reason; int8_t rssi; } wifi_event_sta_disconnected_t;
typedef void (*esp_event_handler_t)(void *, esp_event_base_t, int32_t, void *);
inline esp_err_t esp_event_handler_register(esp_event_base_t, int32_t, esp_event_handler_t, void *) { return ESP_OK; }

// ---- esp_http_client: not implemented (every open fails: pictures, feeds' web reads, the panel's own HA link)
// TODO (a real port): libcurl behind the same open / fetch_headers / read calls
typedef enum { HTTP_METHOD_GET, HTTP_METHOD_POST } esp_http_client_method_t;
typedef enum { HTTP_EVENT_ERROR, HTTP_EVENT_ON_CONNECTED, HTTP_EVENT_HEADERS_SENT, HTTP_EVENT_ON_HEADER, HTTP_EVENT_ON_DATA, HTTP_EVENT_ON_FINISH, HTTP_EVENT_DISCONNECTED, HTTP_EVENT_REDIRECT } esp_http_client_event_id_t;
struct esp_http_client;
typedef struct esp_http_client *esp_http_client_handle_t;
typedef struct { esp_http_client_event_id_t event_id; esp_http_client_handle_t client; void *data; int data_len; void *user_data; char *header_key; char *header_value; } esp_http_client_event_t;
typedef esp_err_t (*http_event_handle_cb)(esp_http_client_event_t *);
typedef struct {
  const char *url = nullptr, *host = nullptr, *path = nullptr, *user_agent = nullptr, *cert_pem = nullptr;
  int port = 0, timeout_ms = 0, buffer_size = 0, buffer_size_tx = 0, max_redirection_count = 0;
  bool disable_auto_redirect = false, keep_alive_enable = false, is_async = false, skip_cert_common_name_check = false;
  esp_http_client_method_t method = HTTP_METHOD_GET;
  http_event_handle_cb event_handler = nullptr;
  void *user_data = nullptr;
  esp_err_t (*crt_bundle_attach)(void *conf) = nullptr;
} esp_http_client_config_t;
struct esp_http_client { int dummy; };
inline esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *) { return new esp_http_client{0}; }
inline esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { delete c; return ESP_OK; }
inline esp_err_t esp_http_client_close(esp_http_client_handle_t) { return ESP_OK; }
inline esp_err_t esp_http_client_open(esp_http_client_handle_t, int) { return ESP_ERR_NOT_SUPPORTED; }
inline int64_t esp_http_client_fetch_headers(esp_http_client_handle_t) { return -1; }
inline int esp_http_client_get_status_code(esp_http_client_handle_t) { return 0; }
inline int esp_http_client_read(esp_http_client_handle_t, char *, int) { return -1; }
inline bool esp_http_client_is_chunked_response(esp_http_client_handle_t) { return false; }
inline bool esp_http_client_is_complete_data_received(esp_http_client_handle_t) { return false; }
inline esp_err_t esp_http_client_set_header(esp_http_client_handle_t, const char *, const char *) { return ESP_OK; }
inline esp_err_t esp_http_client_get_header(esp_http_client_handle_t, const char *, char **v) { *v = nullptr; return ESP_FAIL; }
inline esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t) { return ESP_FAIL; }
inline esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }

// ---- esp_transport (Energy's websocket reads): not implemented, every connect fails
struct esp_transport_item_t { int dummy; };
typedef esp_transport_item_t *esp_transport_handle_t;
inline esp_transport_handle_t esp_transport_tcp_init() { return new esp_transport_item_t{0}; }
inline esp_transport_handle_t esp_transport_ssl_init() { return new esp_transport_item_t{0}; }
inline esp_transport_handle_t esp_transport_ws_init(esp_transport_handle_t) { return new esp_transport_item_t{0}; }
inline void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t, esp_err_t (*)(void *)) {}
inline esp_err_t esp_transport_ws_set_path(esp_transport_handle_t, const char *) { return ESP_OK; }
inline int esp_transport_connect(esp_transport_handle_t, const char *, int, int) { return -1; }
inline int esp_transport_read(esp_transport_handle_t, char *, int, int) { return -1; }
inline int esp_transport_close(esp_transport_handle_t) { return 0; }
inline esp_err_t esp_transport_destroy(esp_transport_handle_t t) { delete t; return ESP_OK; }
typedef enum { WS_TRANSPORT_OPCODES_CONT = 0, WS_TRANSPORT_OPCODES_TEXT = 1, WS_TRANSPORT_OPCODES_BINARY = 2, WS_TRANSPORT_OPCODES_CLOSE = 8, WS_TRANSPORT_OPCODES_PING = 9, WS_TRANSPORT_OPCODES_PONG = 10, WS_TRANSPORT_OPCODES_FIN = 0x80 } ws_transport_opcodes_t;
inline int esp_transport_ws_send_raw(esp_transport_handle_t, ws_transport_opcodes_t, const char *, int, int) { return -1; }
inline int esp_transport_ws_get_read_opcode(esp_transport_handle_t) { return 0; }
inline int esp_transport_ws_get_read_payload_len(esp_transport_handle_t) { return 0; }

// ---- httpd (ESP-IDF's HTTP server, under ESPHome's web_server_idf): nothing listens on the host
struct httpd_req { int method; };
typedef struct httpd_req httpd_req_t;
typedef void *httpd_handle_t;
#define HTTPD_RESP_USE_STRLEN -1
#define HTTPD_200 "200 OK"
#define HTTPD_204 "204 No Content"
#define HTTPD_400 "400 Bad Request"
#define HTTPD_404 "404 Not Found"
#define HTTPD_500 "500 Internal Server Error"
inline esp_err_t httpd_resp_send(httpd_req_t *, const char *, ssize_t) { return ESP_OK; }
inline esp_err_t httpd_resp_send_chunk(httpd_req_t *, const char *, ssize_t) { return ESP_OK; }
inline esp_err_t httpd_resp_set_hdr(httpd_req_t *, const char *, const char *) { return ESP_OK; }
inline esp_err_t httpd_resp_set_type(httpd_req_t *, const char *) { return ESP_OK; }
inline esp_err_t httpd_resp_set_status(httpd_req_t *, const char *) { return ESP_OK; }

// ---- the pictures' arena (renderer core/img_arena.h is ESP_PLATFORM only): plain malloc on the host
namespace fw::img::arena {
inline bool init(size_t) { return true; }
inline bool mine(const void *) { return false; }
inline void *alloc(size_t n) { return ::malloc(n); }
inline void *alloc_shared_first(size_t n) { return ::malloc(n); }
inline void free(void *p) { ::free(p); }
inline void *realloc(void *p, size_t n) { return ::realloc(p, n); }
inline size_t largest() { return 16u << 20; }
inline size_t size() { return 0; }
}  // namespace fw::img::arena
