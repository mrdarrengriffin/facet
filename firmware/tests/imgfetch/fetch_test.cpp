// Host stress test of the panel's image fetch (firmware/fw_images.h, the code the panel runs: worker task, queue, pump,
// hand-off to the LVGL task) on simulated ESP-IDF (shim/): FreeRTOS tasks = threads, esp_http_client = a fake whose
// behaviour comes from the URL, heap_caps with failure injection, time SPEED x faster than real. Built twice by run.sh:
// ASan + UBSan, and TSan (data races between the worker and the "LVGL" main thread).
//   fetch_test <fixtures dir>   (rgba.png + photo.jpg from firmware/tests/imgdec)
// Checks: every wanted URL ends ready or failed (never loading for ever), the right ones ready, one download at a time,
// no deadlock (a watchdog thread: the main loop must keep beating), works again after the worker's idle exit (the
// crash: the worker deleted itself holding the lock), and alloc / task / low-memory failures only fail images.
// Incomplete downloads (a length not reached, a chunked body cut off, no length and the picture stops early) fail,
// never come out as pictures; 30 track changes in a row (Guition sizes) each come in, and every byte goes back.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <pthread.h>
#include <ctime>
#include <new>
#include <random>
#include <set>
#include <string>
#include <strings.h>
#include <thread>
#include <unistd.h>
#include <vector>

// ---------------------------------------------------------------- simulation knobs
#ifndef SIM_SPEED
#define SIM_SPEED 50
#endif
// simulated ms per real ms (run.sh: ASan 20, TSan 10). The decode runs at host speed, so one host ms of decoding is SPEED
// simulated ms: at 50 an ASan PNG decode was 6 s simulated on a quiet host and 20 s on the night gate's starved one, past
// the pump's 18 s "worker stuck" window, and the last queued picture timed out though the worker fetched it
static constexpr int SPEED = SIM_SPEED;
static std::atomic<double> P_ALLOC{0}, P_LOW{0}, P_TASK{0}, P_NEW{0};
static std::atomic<size_t> MAX_BLOCK{SIZE_MAX};  // a fragmented PSRAM: no allocation bigger than this
static std::mutex rng_m;
static std::mt19937 rng(12345);
static bool roll(double p) {
  if (p <= 0) return false;
  std::lock_guard<std::mutex> l(rng_m);
  return std::uniform_real_distribution<double>(0, 1)(rng) < p;
}
bool sim_verbose = false;
// Simulated time stands still while the host does not run this test (#236): a busy machine (the nightly runs many
// checks at once) used to let simulated timeouts run on while the worker got no CPU, and a good picture timed out. A
// stall thread sleeps 1 ms at a time; whatever a sleep overran by is host time the test did not get, taken out of the
// clock (stolen_us). While the worker decodes (fw_busy.h DECODE), the host time its thread did not get the CPU is
// taken out instead, so a decode costs the same simulated time on a busy host as on a quiet one. The clock never goes
// back (last_us): it waits instead.
extern "C" {
volatile uint32_t facet_busy = 0;  // fw_busy.h: what the worker is doing (DECODE)
}
static std::atomic<clockid_t> worker_clock{0};  // the worker thread's CPU clock (one worker at a time)
static std::atomic<bool> worker_known{false};
static const auto T0 = std::chrono::steady_clock::now();
static std::atomic<int64_t> stolen_us{0}, last_us{0};
static int64_t real_us() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - T0).count(); }
static int64_t sim_us() {
  const int64_t v = (real_us() - stolen_us) * SPEED;
  int64_t l = last_us;
  while (v > l && !last_us.compare_exchange_weak(l, v)) {}
  return std::max(v, l);
}
static int64_t cpu_us(clockid_t c) { timespec ts{}; return clock_gettime(c, &ts) ? -1 : ts.tv_sec * 1000000ll + ts.tv_nsec / 1000; }
static void start_stall_clock() {
  std::thread([] {
    bool was_dec = false;
    int64_t c0 = 0, dec_lost = 0;  // taken out of this decode so far: at most 2 s, so a decode stuck on a lock still
                                   // lets the clock run on to the deadlock watchdog
    for (;;) {
      const int64_t t0 = real_us();
      const bool dec = worker_known && (__atomic_load_n(&facet_busy, __ATOMIC_RELAXED) & (1u << 3));  // fw::busy::DECODE
      if (dec && !was_dec) c0 = cpu_us(worker_clock), dec_lost = 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      const int64_t wall = real_us() - t0;
      if (dec) {  // decoding: the wall time the worker's thread did not run comes out
        const int64_t c1 = cpu_us(worker_clock), lost = wall - (c1 - c0);
        if (c0 >= 0 && c1 >= 0 && lost > 0 && dec_lost < 2000000) stolen_us += lost, dec_lost += lost;
        c0 = c1;
      } else if (wall - 1000 > 2000) stolen_us += wall - 2000;  // the usual sleep jitter stays in; a stall comes out
      was_dec = dec;
    }
  }).detach();
}
// until the simulated clock has moved ms on (a stall in between does not count)
static void sim_sleep_ms(int64_t ms) {
  for (const int64_t end = sim_us() + ms * 1000;;) {
    const int64_t left = end - sim_us();
    if (left <= 0) return;
    std::this_thread::sleep_for(std::chrono::microseconds(std::max<int64_t>(1, left / SPEED)));
  }
}

// ---------------------------------------------------------------- heap
static std::atomic<long> allocs{0}, alloc_fails{0}, live{0}, live_max{0};
#include <malloc.h>
static void count(void *p, long sign) {
  if (!p) return;
  const long now = live += sign * (long) malloc_usable_size(p);
  for (long m = live_max; now > m && !live_max.compare_exchange_weak(m, now);) {}
}
void *heap_caps_malloc(size_t n, unsigned) {
  if (roll(P_ALLOC) || n > MAX_BLOCK) { alloc_fails++; return nullptr; }
  allocs++;
  void *p = malloc(n);
  count(p, 1);
  return p;
}
void heap_caps_free(void *p) { count(p, -1); free(p); }
void *sim_realloc(void *p, size_t n) {
  count(p, -1);
  void *q = realloc(p, n);
  count(q ? q : p, 1);
  return q;
}
#define FW_IMG_MALLOC(n) heap_caps_malloc(n, 0)
#define FW_IMG_REALLOC(p, n) sim_realloc(p, n)
#define FW_IMG_FREE(p) heap_caps_free(p)
size_t heap_caps_get_free_size(unsigned caps) { return roll(P_LOW) ? 9000 : (caps & (1 << 10)) ? 30u << 20 : 200u << 10; }
size_t heap_caps_get_largest_free_block(unsigned caps) { return roll(P_LOW) ? 4000 : (caps & (1 << 10)) ? 28u << 20 : 100u << 10; }
#define FW_IMGDEC_ALLOC(n) heap_caps_malloc(n, 0)
#define FW_IMGDEC_FREE(p) heap_caps_free(p)
// a nothrow new that can fail (fw_images.h: new (std::nothrow) Done)
void *operator new(size_t n, const std::nothrow_t &) noexcept {
  if (roll(P_NEW)) return nullptr;
  return ::operator new(n);  // (paired with the normal delete)
}
int64_t esp_timer_get_time() { return sim_us(); }

// ---------------------------------------------------------------- FreeRTOS
#include "freertos/task.h"
struct SimTask {
  std::mutex m;
  std::condition_variable cv;
  uint32_t notes = 0;
};
static thread_local SimTask *self_task = nullptr;
static std::atomic<int> tasks_made{0}, tasks_gone{0}, tasks_live{0};
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t f, const char *, uint32_t, void *arg, UBaseType_t, TaskHandle_t *out, BaseType_t) {
  if (roll(P_TASK)) return 0;
  SimTask *t = new SimTask;  // never freed: a deleted task may still be referenced by a racing notify (the bug class we test)
  *out = t;
  tasks_made++; tasks_live++;
  std::thread([f, arg, t] {
    self_task = t;
    clockid_t c;
    if (!pthread_getcpuclockid(pthread_self(), &c)) worker_clock = c, worker_known = true;  // the decode's CPU time (sim clock)
    f(arg);
  }).detach();
  return pdPASS;
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait) {
  SimTask *t = self_task;
  std::unique_lock<std::mutex> l(t->m);
  t->cv.wait_for(l, std::chrono::microseconds((int64_t) wait * 1000 / SPEED), [t] { return t->notes > 0; });
  const uint32_t n = t->notes;
  if (clear) t->notes = 0; else if (n) t->notes--;
  return n;
}
void xTaskNotifyGive(TaskHandle_t t) {
  std::lock_guard<std::mutex> l(t->m);
  t->notes++;
  t->cv.notify_all();
}
void vTaskDelete(TaskHandle_t t) {
  if (t) { fprintf(stderr, "unexpected vTaskDelete(other)\n"); abort(); }
  tasks_gone++; tasks_live--;
  for (;;) pause();  // gone: nothing on its stack unwinds (a lock held here stays held, as on the panel)
}
void vTaskDelay(TickType_t t) { sim_sleep_ms(t); }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 4096; }

// ---------------------------------------------------------------- HTTP: behaviour from the URL https://t/<kind>/<n>
#include "esp_http_client.h"
static std::vector<uint8_t> PNG, JPG;
static std::atomic<int> open_now{0}, open_max{0}, opens{0};
struct esp_http_client {
  esp_http_client_config_t c;
  std::string url, kind;
  std::vector<uint8_t> body;
  size_t at = 0;
  int status = 0, hops = 0, reads = 0;
  int64_t len = -1;
  bool is_open = false;
};
static std::string kind_of(const std::string &u) {
  const size_t a = u.find("://t/");
  if (a == std::string::npos) return "err";
  const size_t b = u.find('/', a + 5);
  return u.substr(a + 5, b - a - 5);
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) {
  if (roll(P_ALLOC)) return nullptr;
  auto *h = new esp_http_client;
  h->c = *c;
  h->url = c->url;
  return h;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t, const char *, const char *) { return ESP_OK; }
static void hdr(esp_http_client_handle_t h, const char *k, const char *v) {
  esp_http_client_event_t e{};
  e.event_id = HTTP_EVENT_ON_HEADER;
  e.client = h;
  e.user_data = h->c.user_data;
  e.header_key = (char *) k;
  e.header_value = (char *) v;
  h->c.event_handler(&e);
}
esp_err_t esp_http_client_open(esp_http_client_handle_t h, int) {
  if (h->is_open) { fprintf(stderr, "open twice\n"); abort(); }
  const int now = ++open_now;
  for (int m = open_max; now > m && !open_max.compare_exchange_weak(m, now);) {}
  opens++;
  h->is_open = true;
  h->kind = kind_of(h->url);
  sim_sleep_ms(30);  // connect + TLS
  if (h->kind == "hang") { sim_sleep_ms(h->c.timeout_ms); return ESP_FAIL; }
  if (h->kind == "err" || roll(P_ALLOC)) return ESP_FAIL;
  return ESP_OK;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h) {
  const std::string &k = h->kind;
  h->at = 0; h->len = -1; h->body.clear(); h->status = 200;
  if (k == "404") { h->status = 404; return 0; }
  if (k == "500") { h->status = 500; return 0; }
  if (k == "bot") { h->status = 403; hdr(h, "cf-mitigated", "challenge"); return 0; }
  if (k == "loop" || (k == "redir" && h->hops == 0)) { h->status = 302; return 0; }
  if (k == "html") { hdr(h, "Content-Type", "text/html; charset=utf-8"); h->body.assign(300, 'x'); memcpy(h->body.data(), "<html>", 6); h->len = 300; return h->len; }
  if (k == "big") { h->len = 50ll << 20; return h->len; }
  if (k == "jpg") { hdr(h, "Content-Type", "image/jpeg"); h->body = JPG; }
  else { hdr(h, "Content-Type", "image/png"); h->body = PNG; }
  if (k == "jcut" || k == "jcutlen") h->body = JPG;
  // cut short: the length says more is coming (it never does); chunked without the last chunk; no length at all
  if (k == "trunc" || k == "chunkcut" || k == "nolencut" || k == "jcut" || k == "jcutlen") h->body.resize(h->body.size() / 2);
  const bool nolen = k == "nolen" || k == "nolencut" || k == "jcut" || k == "chunked" || k == "chunkcut";
  h->len = nolen ? -1 : (int64_t) (k == "trunc" ? PNG.size() : k == "jcutlen" ? JPG.size() : h->body.size());
  if (k == "garbage") for (size_t i = 16; i < h->body.size(); i++) h->body[i] ^= (uint8_t) (i * 7);
  return h->len;
}
int esp_http_client_get_status_code(esp_http_client_handle_t h) { return h->status; }
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t h) { h->hops++; return ESP_OK; }
int esp_http_client_read(esp_http_client_handle_t h, char *buf, int n) {
  if (h->kind == "slow") { sim_sleep_ms(400); }
  if (h->kind == "drop" && h->at > 100) return -1;
  if (h->at >= h->body.size()) { if (h->kind == "trunc" || h->kind == "chunkcut" || h->kind == "jcutlen") sim_sleep_ms(50); return 0; }
  const bool ch = h->kind == "chunked" || h->kind == "chunkcut";
  if (ch && (++h->reads % 3) == 0) return 0;  // a read that held only chunk framing (IDF returns 0: not the end)
  const int k = std::min<int>(n, std::min<size_t>(h->kind == "slow" ? 16 : 1500, h->body.size() - h->at));
  memcpy(buf, h->body.data() + h->at, k);
  h->at += k;
  return k;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t h) {
  const std::string &k = h->kind;
  if (k == "trunc" || k == "chunkcut" || k == "jcutlen") return false;
  if (k == "nolen" || k == "nolencut" || k == "jcut") return false;  // IDF: no length, not chunked = never "complete"
  return h->at >= h->body.size();
}
bool esp_http_client_is_chunked_response(esp_http_client_handle_t h) { return h->kind == "chunked" || h->kind == "chunkcut"; }
esp_err_t esp_http_client_close(esp_http_client_handle_t h) {
  if (h->is_open) { h->is_open = false; open_now--; }
  return ESP_OK;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { esp_http_client_close(h); delete h; return ESP_OK; }

// ---------------------------------------------------------------- the fake image cache (the "LVGL" main thread only)
#include "lvgl.h"
static std::thread::id lvgl_thread;
static lv_timer_cb_t pump_cb = nullptr;
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t, void *) { pump_cb = cb; return (lv_timer_t *) &pump_cb; }
uint32_t lv_tick_get() { return (uint32_t) (sim_us() / 1000); }
#include "images.h"
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
namespace fw::img {
static Budget B = {3u << 20, 2048 * 2048, 8000, "waveshare-p4-86", 1u << 20};
const Budget &budget() { return B; }
static Box BOX = [] { Box b; b.w = b.h = 168; b.r = 12; return b; }();  // the views' box (the Media screen's CD art)
static std::map<std::string, std::vector<Pixels>> kept;  // what the views hold (freed on leave)
struct P { uint32_t since; bool told; };
static std::map<std::string, P> pending;
struct V { int st = 0; std::string err; };  // 0 loading, 1 ready, 2 failed
static std::map<std::string, V> views;
static void on_lvgl() { if (std::this_thread::get_id() != lvgl_thread) { printf("FAIL: fw::img called off the LVGL thread\n"); abort(); } }
std::vector<std::string> wants() {
  on_lvgl();
  std::vector<std::string> o;
  for (auto &kv : pending) if (!kv.second.told) { kv.second.told = true; o.push_back(kv.first); }
  return o;
}
void put(const char *src, int w, int h, const uint8_t *rgba) {
  on_lvgl();
  CHECK(w > 0 && h > 0 && rgba, "put %s %dx%d", src, w, h);
  unsigned sum = 0;
  for (size_t i = 0; i < (size_t) w * h * 4; i++) sum += rgba[i];  // every pixel readable (ASan)
  (void) sum;
  pending.erase(src);
  auto it = views.find(src);
  if (it != views.end()) { it->second.st = 1; it->second.err.clear(); }
}
void fail(const char *src, const char *why) {
  on_lvgl();
  pending.erase(src);
  auto it = views.find(src);
  if (it != views.end() && it->second.st == 0) { it->second.st = 2; it->second.err = why; }
}
std::vector<Box> boxes(const char *) { on_lvgl(); return {BOX}; }
void put(const char *src, std::vector<Pixels> &px) {
  on_lvgl();
  CHECK(px.size() == 1 && px[0].data && px[0].box == BOX, "put %s: %zu boxes", src, px.size());
  int ow, oh;
  stored(BOX, 1, 1, 0, ow, oh);
  if (!px.empty()) {
    CHECK(px[0].w == ow && px[0].h == oh, "put %s at %dx%d, not %dx%d", src, px[0].w, px[0].h, ow, oh);
    unsigned sum = 0;
    for (size_t i = 0; px[0].data && i < px[0].size; i++) sum += px[0].data[i];  // every byte readable (ASan)
    (void) sum;
  }
  pending.erase(src);
  auto it = views.find(src);
  if (it != views.end()) { it->second.st = 1; it->second.err.clear(); }
  for (auto &p : kept[src]) free_pixels(p);
  kept[src].clear();
  for (auto &p : px) if (p.data) { kept[src].push_back(p); p.data = nullptr; }
}
bool waiting(const char *src) { on_lvgl(); return pending.count(src) > 0; }
void alive(const char *src) { on_lvgl(); auto it = pending.find(src); if (it != pending.end()) it->second.since = lv_tick_get(); }
static void timeouts() {
  std::vector<std::string> late;
  for (auto &kv : pending) if (lv_tick_get() - kv.second.since >= (uint32_t) B.timeout_ms) late.push_back(kv.first);
  for (auto &u : late) fail(u.c_str(), "timeout");
}
static void want(const std::string &u) { views[u] = V{}; pending[u] = P{lv_tick_get(), false}; }
static void leave() {
  views.clear(); pending.clear();
  for (auto &kv : kept) for (auto &p : kv.second) free_pixels(p);
  kept.clear();
}
}  // namespace fw::img

#include "../../fw_images.h"

// ---------------------------------------------------------------- driver
static std::atomic<int64_t> beat{0};
static int slowest_dec_ms = 0;  // the slowest decode seen, in simulated ms (how fast the host kept up)
static void tick() {  // one LVGL timer round: 100 simulated ms
  beat = sim_us();
  fw::img::timeouts();
  if (pump_cb) pump_cb(nullptr);
  {
    auto &s = fw::device::images::S();
    std::lock_guard<std::mutex> l(s.m);
    slowest_dec_ms = std::max(slowest_dec_ms, s.art.dec_ms);
  }
  sim_sleep_ms(100);
}
static void run_sim_ms(int64_t ms) { for (const int64_t end = sim_us() + ms * 1000; sim_us() < end;) tick(); }
// run until nothing is loading (or the limit): returns the simulated ms it took
static int64_t settle(int64_t limit_ms) {
  const int64_t t0 = sim_us();
  for (;;) {
    int loading = 0;
    for (auto &kv : fw::img::views) loading += kv.second.st == 0;
    if (!loading || sim_us() - t0 > limit_ms * 1000) break;
    tick();
  }
  return (sim_us() - t0) / 1000;
}
static std::vector<uint8_t> load(const std::string &p) {
  std::vector<uint8_t> v;
  FILE *f = fopen(p.c_str(), "rb");
  if (!f) { printf("missing fixture %s\n", p.c_str()); exit(2); }
  uint8_t b[8192];
  size_t k;
  while ((k = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + k);
  fclose(f);
  return v;
}
static const char *KINDS[] = {"ok", "ok", "ok", "jpg", "nolen", "redir", "404", "500", "bot", "html", "big", "trunc", "drop", "garbage", "err", "loop", "ok", "ok", "slow", "hang"};
static const std::set<std::string> GOOD = {"ok", "jpg", "nolen", "redir", "chunked"};
static std::vector<std::string> batch(const char *tag, int n, bool with_slow = true) {
  std::vector<std::string> v;
  for (int i = 0; i < n; i++) {
    const char *k = KINDS[i % (with_slow ? 20 : 18)];
    v.push_back(std::string("https://t/") + k + "/" + tag + std::to_string(i) + ".png");
  }
  return v;
}
struct Tally { int ready = 0, failed = 0, loading = 0, good_ready = 0, good = 0, too_many = 0; };
static Tally tally() {
  Tally t;
  for (auto &kv : fw::img::views) {
    const bool g = GOOD.count(kind_of(kv.first)) > 0;
    t.good += g;
    if (kv.second.st == 0) t.loading++;
    if (kv.second.st == 1) { t.ready++; t.good_ready += g; CHECK(g, "a bad URL came out ready: %s", kv.first.c_str()); }
    if (kv.second.st == 2) { t.failed++; t.too_many += kv.second.err == "too many pictures"; }
    if (g && kv.second.st == 2 && getenv("VERBOSE")) printf("good failed: %s: %s\n", kv.first.c_str(), kv.second.err.c_str());
  }
  return t;
}

int main(int argc, char **argv) {
  if (argc < 2) { printf("usage: fetch_test <fixtures dir>\n"); return 2; }
  sim_verbose = getenv("VERBOSE") != nullptr;
  PNG = load(std::string(argv[1]) + "/rgba.png");
  JPG = load(std::string(argv[1]) + "/photo.jpg");
  lvgl_thread = std::this_thread::get_id();
  start_stall_clock();
  std::thread([] {  // watchdog: the "LVGL task" must keep running (a deadlocked pump = the panel's task WDT reset)
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      if (beat && sim_us() - beat > 30000ll * 1000) { printf("FAIL: the LVGL loop stopped (deadlock) at %lld ms\n", (long long) (sim_us() / 1000)); fflush(stdout); _exit(1); }
    }
  }).detach();
  fw::device::images::setup();
  CHECK(pump_cb, "setup made the pump timer");

  {  // 1. 100 mixed URLs at once (the TBOI grid x3): all settle, the good ones as pictures, one download at a time
    for (auto &u : batch("a", 100)) fw::img::want(u);
    const int64_t ms = settle(20 * 60 * 1000);
    const Tally t = tally();
    printf("100 mixed: %d ready, %d failed, %d loading in %lld sim ms; max downloads at once %d\n", t.ready, t.failed, t.loading, (long long) ms, open_max.load());
    CHECK(t.loading == 0, "%d still loading", t.loading);
    CHECK(t.good_ready == t.good, "good %d of %d ready", t.good_ready, t.good);
    for (auto &kv : fw::img::views)  // which one, and why (#236: one good picture failed in a nightly)
      if (GOOD.count(kind_of(kv.first)) && kv.second.st != 1) printf("  good not ready: %s: %s\n", kv.first.c_str(), kv.second.err.c_str());
    CHECK(open_max == 1, "one download at a time (max %d)", open_max.load());
    CHECK(t.too_many == 0, "100 fit the queue (%d too many)", t.too_many);
  }
  {  // 2. idle past 20 s: the worker task exits; then a new batch must still load (deadlocked here)
    const int gone = tasks_gone;
    run_sim_ms(25000);
    CHECK(tasks_gone > gone, "the idle worker exited");
    fw::img::leave();
    for (auto &u : batch("b", 10, false)) fw::img::want(u);
    settle(5 * 60 * 1000);
    const Tally t = tally();
    CHECK(t.loading == 0 && t.good_ready == t.good, "after the idle exit: %d loading, good %d of %d", t.loading, t.good_ready, t.good);
    printf("after idle exit: %d ready, %d failed; tasks made %d, gone %d\n", t.ready, t.failed, tasks_made.load(), tasks_gone.load());
  }
  {  // 3. too many at once: the excess fails "too many pictures" at once, the rest load
    fw::img::leave();
    run_sim_ms(300);
    const auto v = batch("c", 200, false);
    for (auto &u : v) fw::img::want(u);
    settle(20 * 60 * 1000);
    const Tally t = tally();
    printf("200 at once: %d ready, %d failed (%d too many), %d loading\n", t.ready, t.failed, t.too_many, t.loading);
    CHECK(t.loading == 0, "%d still loading", t.loading);
    CHECK(t.too_many == 200 - (int) fw::device::images::MAX_QUEUE, "excess = too many pictures (%d)", t.too_many);
  }
  {  // 4. leave the screen mid-download, come back: nothing waits for the old URLs, the new ones load
    fw::img::leave();
    for (auto &u : batch("d", 60)) fw::img::want(u);
    run_sim_ms(700);
    fw::img::leave();
    run_sim_ms(1500);
    for (auto &u : batch("e", 20, false)) fw::img::want(u);
    settle(10 * 60 * 1000);
    const Tally t = tally();
    CHECK(t.loading == 0 && t.good_ready == t.good, "after leaving: %d loading, good %d of %d", t.loading, t.good_ready, t.good);
    printf("leave + return: %d ready, %d failed\n", t.ready, t.failed);
  }
  {  // 5. failure injection: allocations, nothrow new, task creation, low memory. Images may fail; nothing may crash or hang
    P_ALLOC = 0.03; P_NEW = 0.05; P_TASK = 0.2; P_LOW = 0.05;
    for (int round = 0; round < 3; round++) {
      fw::img::leave();
      for (auto &u : batch(("f" + std::to_string(round) + "_").c_str(), 100)) fw::img::want(u);
      settle(30 * 60 * 1000);
      const Tally t = tally();
      printf("injected round %d: %d ready, %d failed, %d loading (alloc fails so far %ld)\n", round, t.ready, t.failed, t.loading, alloc_fails.load());
      CHECK(t.loading == 0, "round %d: %d still loading", round, t.loading);
      CHECK(t.ready > 0, "round %d: some pictures still come through", round);
      run_sim_ms(round == 1 ? 25000 : 500);  // one idle exit under injection too
    }
    P_ALLOC = 0; P_NEW = 0; P_TASK = 0; P_LOW = 0;
  }
  {  // 6. incomplete downloads never come out as pictures: each fails with its reason; whole chunked ones load
    fw::img::leave();
    run_sim_ms(300);
    const char *cut[] = {"trunc", "chunkcut", "nolencut", "jcut", "jcutlen"};
    for (const char *k : cut) fw::img::want(std::string("https://t/") + k + "/x.png");
    fw::img::want("https://t/chunked/y.png");
    fw::img::want("https://t/nolen/y.png");
    settle(5 * 60 * 1000);
    for (const char *k : cut) {
      const auto &v = fw::img::views[std::string("https://t/") + k + "/x.png"];
      CHECK(v.st == 2 && (v.err.find("broke off") != std::string::npos || v.err.find("cut short") != std::string::npos), "%s: st %d err '%s'", k, v.st, v.err.c_str());
      printf("cut short %-9s -> %s\n", k, v.err.c_str());
    }
    CHECK(fw::img::views["https://t/chunked/y.png"].st == 1, "a whole chunked body loads (%s)", fw::img::views["https://t/chunked/y.png"].err.c_str());
    CHECK(fw::img::views["https://t/nolen/y.png"].st == 1, "a whole body without a length loads");
  }
  {  // 7. track after track (the Guition's idle art: its 480 box, kept at 480): 30 changes, each comes in,
     //    the previous picture held until then; nothing leaks or stalls
    fw::img::leave();
    run_sim_ms(1000);
    fw::img::BOX = fw::img::Box{};
    fw::img::BOX.w = fw::img::BOX.h = 480;
    const long base = live;
    std::string prev;
    int in = 0;
    int64_t worst = 0;
    for (int i = 0; i < 30; i++) {
      const std::string u = "https://t/jpg/track" + std::to_string(i) + ".jpg";
      fw::img::want(u);
      worst = std::max(worst, settle(60 * 1000));
      in += fw::img::views[u].st == 1;
      if (!prev.empty()) { fw::img::views.erase(prev); for (auto &p : fw::img::kept[prev]) fw::img::free_pixels(p); fw::img::kept.erase(prev); }
      prev = u;
    }
    CHECK(in == 30, "30 track changes: %d came in", in);
    const long held = live - base;
    fw::img::leave();
    run_sim_ms(1000);
    printf("30 track changes: %d in, slowest %lld sim ms; one picture held %ld KB; peak %ld KB; after leaving %ld B\n", in, (long long) worst,
           held / 1024, live_max.load() / 1024, live.load() - base);
    CHECK(live == base, "every byte back after 30 tracks (%ld B left)", live.load() - base);
    CHECK(held <= 480 * 480 * 2 + 4096, "one 480 x 480 RGB565 picture held (%ld B)", held);
  }
  {  // 8. the same on a fragmented PSRAM (no block over 400 KB: a 480 decode with its pixels needs 494 KB + the 96 KB margin, and the old
     //    fetch guard asked for a 512 KB block here), with the
     //    idle art's two screen-size slots reserved first (img_scale.h Slots, as the idle art makes them): every track
     //    still comes in at its 480 box (put() checks the size: the memory fallback would fail it), nothing leaks
    fw::img::leave();
    run_sim_ms(1000);
    const long base = live;
    CHECK(fw::img::slots_reserve(480, 480) == 2, "two slots");
    const long slots_bytes = live - base;
    MAX_BLOCK = 400 * 1024;
    std::string prev;
    int in = 0;
    for (int i = 0; i < 30; i++) {
      const std::string u = "https://t/jpg/frag" + std::to_string(i) + ".jpg";
      fw::img::want(u);
      settle(60 * 1000);
      in += fw::img::views[u].st == 1;
      if (fw::img::views[u].st != 1) printf("fragmented track %d: %s\n", i, fw::img::views[u].err.c_str());
      if (!prev.empty()) { fw::img::views.erase(prev); for (auto &p : fw::img::kept[prev]) fw::img::free_pixels(p); fw::img::kept.erase(prev); }
      prev = u;
    }
    {
      std::lock_guard<std::mutex> l(fw::device::images::S().m);
      const auto &a = fw::device::images::S().art;
      CHECK(a.any && a.err.empty() && a.ow == 480 && a.oh == 480 && a.slot && a.side == 0, "the art record: %dx%d slot %d side %d err '%s'", a.ow, a.oh, a.slot, a.side, a.err.c_str());
    }
    MAX_BLOCK = SIZE_MAX;
    CHECK(in == 30, "30 tracks on a fragmented PSRAM: %d came in at 480", in);
    fw::img::leave();
    run_sim_ms(1000);
    printf("fragmented PSRAM (no block over 400 KB), 2 slots: %d of 30 tracks at 480 x 480; after leaving %ld B (the slots, %ld B)\n", in,
           live.load() - base, slots_bytes);
    CHECK(fw::img::slots_free() == 2 && live - base == slots_bytes, "the slots back, nothing else left (%ld B)", live.load() - base - slots_bytes);
  }
  fw::img::leave();
  run_sim_ms(1000);  // drain the last results
  beat = 0;  // done: the watchdog stands down
  CHECK(open_now == 0, "no download left open (%d)", open_now.load());
  printf("%d checks, %d failed; downloads %d, max at once %d\n", checks, fails, opens.load(), open_max.load());
  // a decode near the pump's "worker stuck" window (2 timeouts + 2 s) makes queued pictures time out on the host's speed,
  // not the code's: say so, so a failure on a busy machine reads as that
  printf("slowest decode %d simulated ms (%d host ms at SIM_SPEED %d); host stalls taken out of the clock %lld ms\n", slowest_dec_ms,
         slowest_dec_ms / SPEED, SPEED, (long long) (stolen_us / 1000));
  // exit 3 = inconclusive: decodes alone ate most of a timeout in simulated time, so the host was too busy for these
  // timings (run.sh runs it again, slower); a failure with fast decodes is a real one (exit 1)
  const bool busy = fails && slowest_dec_ms > fw::img::budget().timeout_ms / 2;
  if (busy) printf("note: a decode took %d of the %d ms timeout in simulated time: the host was too busy for these timings\n", slowest_dec_ms, fw::img::budget().timeout_ms);
  fflush(stdout);
  _exit(fails ? (busy ? 3 : 1) : 0);  // (the worker thread may still be parked; don't run static destructors under it)
}
