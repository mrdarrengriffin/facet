#pragma once
// A web read for the feeds' direct sources (CONTRACT.md C51a: a source the panel calls itself, such as a public API
// that needs no key). get(url, done) asks the platform for one HTTPS GET; the body comes back in pieces (chunk) and
// the end (finish), on the LVGL task; done(ok, body, why) runs once. Bodies are capped (max bytes, then the read
// fails "too much data"): a feed asks only for what it shows (a small box round home). One read per url at a time
// (asking again while one is open returns the open one's id, its done replaced). A read is ended by finish() (after
// its chunks) or by give() (the whole body).
// The transport is the platform's: on_get(sink) starts the GET (WASM: the host fetches it, core/main.cpp
// fw_net_gets / fw_net_chunk / fw_net_status / fw_net_header / fw_net_got; the panels: the firmware's HTTP task). No
// sink = no transport: get() fails at once with why "no web access on this build".
// The answer's head (head(), read inside done): the HTTP status and a public API's rate-limit headers, so a feed can
// tell "the site said 429, wait until the reset" from "couldn't reach the site", and pace itself to its daily quota. The
// platform hands them over before the end (status(), header(): only the keys below are kept); -1 / 0 = not sent.
// auth: an Authorization header value for this read ("Bearer <token>"; "" = none), for a source the owner gave a key
// (the GitHub feed's optional token). It goes to the sink with the url and nowhere else: never logged, never kept here.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace fw::net {
using Done = std::function<void(bool ok, const std::string &body, const std::string &why)>;
struct Head {
  int status = 0;        // the HTTP status (0 = none: the site was not reached, or the host does not say)
  long limit = -1;       // x-ratelimit-limit: the requests allowed in the window ("500, 500;w=86400" -> 500)
  long remaining = -1;   // x-ratelimit-remaining: what is left of it
  long reset_s = -1;     // x-ratelimit-reset / Retry-After (seconds): when the window starts again; the larger if both
};
const Head &head();  // the head of the answer done is handling now (outside done: the last one)
constexpr size_t MAX_BODY = 128 * 1024;  // the most a feed reads in one go (adsb.lol: ~520 B an aircraft; 50 km round a
                                         // big airport ~50 KB, 100 km ~100 KB)
constexpr uint32_t TIMEOUT_MS = 15000;  // a read open longer fails "timeout"
uint32_t get(const std::string &url, Done done, size_t max = MAX_BODY, const std::string &auth = "");
// a POST of a JSON body (an API that takes its query as JSON: GitHub's GraphQL); otherwise as get()
uint32_t post(const std::string &url, const std::string &body, Done done, size_t max = MAX_BODY, const std::string &auth = "");  // 0 = failed at once (done already called)
void cancel(uint32_t id);  // done is never called for it
bool ready();              // a transport is set
using Sink = void (*)(uint32_t id, const std::string &url, const std::string &auth, const std::string &body);  // body "" = GET
void on_get(Sink f);
void chunk(uint32_t id, const char *p, size_t n);
void status(uint32_t id, int code);                                  // before finish / give
void header(uint32_t id, const std::string &key, const std::string &value);  // any header; the rate-limit ones are kept
void finish(uint32_t id, bool ok, const std::string &why);
void give(uint32_t id, std::string &&body);  // the whole body at once (the panels: moved, never copied), then done(ok)
int open_reads();  // reads open now (tests)
}  // namespace fw::net
