// #235 host stand-in: ESPHome's web_server_base / web_server_idf types, so firmware/fw_device.h's HTTP handlers
// compile. Nothing listens: global_web_server_base is null, so fw::device::setup() registers no handler.
// TODO (a real port): a small POSIX HTTP server behind these types would give the virtual panel /fw/*, /screenshot, the editor.
#pragma once
#include <span>
#include <string>
#include <vector>
#include "esp_http_server.h"
#include "esphome/core/optional.h"
#include "esphome/core/string_ref.h"
namespace esphome::web_server_idf {
enum http_method { HTTP_DELETE = 0, HTTP_GET = 1, HTTP_HEAD = 2, HTTP_POST = 3, HTTP_PUT = 4, HTTP_OPTIONS = 6 };
class AsyncWebServerResponse {
 public:
  virtual ~AsyncWebServerResponse() {}
  void addHeader(const char *, const char *) {}
};
class AsyncWebServerRequest {
 public:
  static constexpr size_t URL_BUF_SIZE = CONFIG_HTTPD_MAX_URI_LEN + 1;
  http_method method() const { return (http_method) req_->method; }
  StringRef url_to(std::span<char, URL_BUF_SIZE> b) const { b[0] = 0; return StringRef(b.data(), 0); }
  bool hasArg(const char *) { return false; }
  std::string arg(const char *) { return ""; }
  std::string arg(const std::string &n) { return arg(n.c_str()); }
  operator httpd_req_t *() const { return req_; }
  optional<std::string> get_header(const char *) const { return {}; }
  void send(AsyncWebServerResponse *r) { delete r; }
  void send(int, const char * = nullptr, const char * = nullptr) {}
  AsyncWebServerResponse *beginResponse(int, const char *) { return new AsyncWebServerResponse(); }
  AsyncWebServerResponse *beginResponse(int, const char *, const std::string &) { return new AsyncWebServerResponse(); }
  AsyncWebServerResponse *beginResponse(int, const char *, const uint8_t *, size_t) { return new AsyncWebServerResponse(); }
 protected:
  httpd_req_t *req_ = nullptr;
};
class AsyncWebHandler {
 public:
  virtual ~AsyncWebHandler() {}
  virtual bool canHandle(AsyncWebServerRequest *) const { return false; }
  virtual void handleRequest(AsyncWebServerRequest *) {}
  virtual void handleUpload(AsyncWebServerRequest *, const std::string &, size_t, uint8_t *, size_t, bool) {}
  virtual void handleBody(AsyncWebServerRequest *, uint8_t *, size_t, size_t, size_t) {}
  virtual bool isRequestHandlerTrivial() const { return true; }
};
class AsyncWebServer {
 public:
  void addHandler(AsyncWebHandler *h) { handlers_.push_back(h); }
 protected:
  std::vector<AsyncWebHandler *> handlers_;
};
}  // namespace esphome::web_server_idf
namespace esphome::web_server_base {
using namespace esphome::web_server_idf;
class WebServerBase {
 public:
  AsyncWebServer *get_server() const { return nullptr; }
  void add_handler(AsyncWebHandler *) {}
};
inline WebServerBase *global_web_server_base = nullptr;
}  // namespace esphome::web_server_base
