// Shared helpers of the HTTP handlers: JSON responses (streamed by web/json_reply, Z-743), bounded body reception
// and query parameters, and the route trampoline with the session activity, the large-work flag (Z-742), the reply
// peaks (Z-743), the state generation and the idle floor pacing (Z-726). The login is in web/auth_basic.cpp. Called
// from httpd handlers (task httpd).
#include "web/http_util.h"

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "app/app_config.h"
#include "core/log.h"
#include "core/mem_busy.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "etag_match.h"
#include "socket_budget.h"
#include "web/auth.h"
#include "web/http_server.h"
#include "web/json_reply.h"
#include "web/reply_send.h"
#include "web_body.h"
#include "web_http_error.h"
#include "web_http_status.h"
#include "web_load.h"
#include "web/ws_push.h"

namespace web
{

namespace
{

constexpr const char *kTag = "http";

} // namespace

// Returns the HTTP status line for `status` (lib/web/web_http_status); a code without a line is a programming error
// (scripts/build/check_status_codes.py): logged once per code per boot and sent as 500.  httpd task.
const char *status_line(int status)
{
  const char *line = http_status::line(status);
  if (line != nullptr)
  {
    return line;
  }
  static http_error::OncePerCode s_logged;
  if (s_logged.first(static_cast<uint16_t>(status)))
  {
    LOGE(kTag, "HTTP status %d has no status line (programming error), sent as 500", status);
  }
  return "500 Internal Server Error";
}

// See http_util.h.
void set_nosniff(httpd_req_t *req)
{
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
}

// See http_util.h.
void set_security_headers(httpd_req_t *req)
{
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  set_nosniff(req);
}

// See http_util.h.
// With an ETag the reply carries 4 headers of its own (Cache-Control, X-Frame-Options, nosniff, ETag), within httpd's
// default limit of 8 (max_resp_headers); the content type is not one of them.
void set_json_headers(httpd_req_t *req, int status, const char *etag)
{
  httpd_resp_set_status(req, status_line(status));
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", etag != nullptr ? "no-cache" : "no-store");
  set_security_headers(req);
  if (etag != nullptr && httpd_resp_set_hdr(req, "ETag", etag) != ESP_OK)
  {
    LOGW(kTag, "ETag of %s not set", req->uri);
  }
}

// See http_util.h.  The value is read only when it fits the buffer whole; a cut value (ESP_ERR_HTTPD_RESULT_TRUNC)
// is no match.
bool etag_matches(httpd_req_t *req, const char *etag)
{
  char inm[etag_match::kHeaderBytes];
  if (etag == nullptr || httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof(inm)) != ESP_OK)
  {
    return false;
  }
  return etag_match::if_none_match(inm, etag);
}

// See http_util.h.
esp_err_t send_not_modified(httpd_req_t *req, const char *etag)
{
  set_json_headers(req, 304, etag);
  return httpd_resp_send(req, nullptr, 0);
}

// Streams `doc` with `status` through the chunk buffer of a JsonReply (Z-743): no copy of the whole text; an
// overflowed document gets the fixed 500 reply.
esp_err_t send_json(httpd_req_t *req, int status, const JsonDocument &doc, const char *etag)
{
  JsonReply reply(req, status, etag);
  reply.document(doc);
  return reply.finish();
}

// Sends serialised JSON with `status` and the headers of every JSON reply (revalidated with `etag`).
esp_err_t send_json_text(httpd_req_t *req, int status, const char *text, std::size_t len, const char *etag)
{
  set_json_headers(req, status, etag);
  return httpd_resp_send(req, text, static_cast<ssize_t>(len));
}

// Sends 302 to `location` without a body and without caching.
esp_err_t send_redirect(httpd_req_t *req, const char *location)
{
  httpd_resp_set_status(req, status_line(302));
  httpd_resp_set_hdr(req, "Location", location);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  set_security_headers(req);
  return httpd_resp_send(req, nullptr, 0);
}

// See http_util.h.
void drop_unread_body(httpd_req_t *req)
{
  if (socket_budget::refuse_shuts_read(req->content_len, cfg::kHttpMaxJsonBody))
  {
    shutdown(httpd_req_to_sockfd(req), SHUT_RD);
  }
}

// Sends {"error": message[, "field": field]} with `status`.
esp_err_t send_error(httpd_req_t *req, int status, const char *message, const char *field)
{
  JsonDocument doc(psram::json());
  doc["error"] = message;
  if (field != nullptr)
  {
    doc["field"] = field;
  }
  return send_json(req, status, doc);
}

namespace
{

// Bodies refused since start because their parse ran out of memory (/api/status "web.json_nomem", A2-11).
std::atomic<uint32_t> s_json_nomem{0};

// Milliseconds since boot, wrapping (the clock of the body deadline).
uint32_t now_ms()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

} // namespace

// Bodies refused since start because their parse ran out of memory.
uint32_t json_nomem_count()
{
  return s_json_nomem.load(std::memory_order_relaxed);
}

namespace
{

// Whole-body receive deadline of `req` (A2-05, lib/web/web_body).
uint32_t body_deadline(const httpd_req_t *req)
{
  return web_body::deadline_ms(req->content_len, cfg::kHttpBodyDeadlineBaseMs, cfg::kHttpBodyMinBytesPerS);
}

// One blocking receive of a body, as the server sets it on the socket.
constexpr uint32_t kBodyRecvTimeoutMs = cfg::kHttpRecvTimeoutS * 1000U;
static_assert(kBodyRecvTimeoutMs < cfg::kWdtTimeoutMs, "a stalled body must end before the request watchdog");

// After a receive timeout: true when another wait would reach the request watchdog, `timeouts` waits after the last
// data at `last_feed`.  The refusal then comes while the guard of tracked_handler() still has time for the reply; no
// feed happens on a timeout, so a stalled client never extends the guard.  httpd task.
bool body_stall_ends(uint32_t last_feed, uint32_t timeouts)
{
  const uint32_t since = web_body::since_feed_ms(last_feed, now_ms(), timeouts, kBodyRecvTimeoutMs);
  return web_body::wait_must_not_start(since, kBodyRecvTimeoutMs, cfg::kWdtTimeoutMs);
}

} // namespace

// Receives the whole body (below `max` bytes, zero-terminated).  Every receive that returned data feeds the request
// watchdog and restarts the count of receive timeouts in a row; the body is refused after too many of them, when
// another wait would reach the request watchdog, or when the whole-body deadline passed (A2-05).  On error sends the
// response (when the socket still works) and returns false.
bool read_body(httpd_req_t *req, char *buf, size_t max, size_t &len)
{
  len = 0;
  if (req->content_len >= max)
  {
    drop_unread_body(req);
    send_error(req, 413, "zbyt duże zapytanie");
    return false;
  }
  const uint32_t start = now_ms();
  const uint32_t deadline = body_deadline(req);
  uint32_t last_feed = start;
  uint32_t timeouts = 0;
  while (len < req->content_len)
  {
    const int r = httpd_req_recv(req, buf + len, req->content_len - len);
    bool stalled = false;
    if (r == HTTPD_SOCK_ERR_TIMEOUT)
    {
      ++timeouts;
      stalled = body_stall_ends(last_feed, timeouts);
    }
    else if (r <= 0)
    {
      return false; // connection lost – no response can be sent
    }
    else
    {
      len += static_cast<size_t>(r);
      timeouts = 0;
      supervisor::feed_request();
      last_feed = now_ms();
    }
    // Stalled, or the deadline passed before the body ended: refused.
    if (len < req->content_len &&
        (stalled || timeouts > cfg::kHttpBodyRecvRetries || web_body::deadline_passed(start, now_ms(), deadline)))
    {
      send_error(req, 400, "przekroczony czas odbioru danych");
      return false;
    }
  }
  buf[len] = '\0';
  return true;
}

namespace
{

// Answers a body whose parse ran out of memory (A2-11): 503, counted in json_nomem_count(), logged.
void send_parse_no_memory(httpd_req_t *req)
{
  s_json_nomem.fetch_add(1, std::memory_order_relaxed);
  LOGW(kTag, "json parse out of memory in %s - 503", req->uri);
  send_error(req, 503, "brak pamięci na przetworzenie zapytania");
}

} // namespace

// Receives and parses a JSON object body below `max_body` bytes into a buffer of the declared size (A2-04: never
// the limit, an empty body refused before any allocation); on error sends 400/413/500/503.
bool read_json(httpd_req_t *req, JsonDocument &doc, size_t max_body)
{
  switch (web_body::check(req->content_len, max_body))
  {
  case web_body::Check::Empty: send_error(req, 400, "niepoprawny JSON"); return false;
  case web_body::Check::TooBig:
    drop_unread_body(req);
    send_error(req, 413, "zbyt duże zapytanie");
    return false;
  case web_body::Check::Ok: break;
  }
  const size_t cap = web_body::alloc_bytes(req->content_len);
  psram::Array<char> buf = psram::make_array<char>(cap);
  if (!buf)
  {
    send_error(req, 500, "brak pamięci");
    return false;
  }
  size_t len = 0;
  if (!read_body(req, buf.get(), cap, len))
  {
    return false;
  }
  switch (web_body::parse_result(deserializeJson(doc, buf.get(), len)))
  {
  case web_body::Parse::BadJson: send_error(req, 400, "niepoprawny JSON"); return false;
  case web_body::Parse::NoMemory: send_parse_no_memory(req); return false;
  case web_body::Parse::Ok: break;
  }
  if (!doc.is<JsonObject>())
  {
    send_error(req, 400, "oczekiwany obiekt JSON");
    return false;
  }
  return true;
}

namespace
{
// ArduinoJson reader over the request body (Z-772): refills its buffer from httpd_req_recv() (bounded receive
// timeouts, every received piece feeds the request watchdog), hands every received piece to the observer first and
// reports the end of input after the body, after a stop by the observer, a lost connection or a stalled body.  httpd
// task.
class BodyStream
{
public:
  // Reads the body of `req` through `buf` of `cap` bytes; `observe` may be nullptr.
  BodyStream(httpd_req_t *req, char *buf, size_t cap, BodyObserver observe, void *ctx)
      : req_(req), buf_(buf), cap_(cap), left_(req->content_len), observe_(observe), ctx_(ctx), start_(now_ms()),
        deadline_(body_deadline(req)), last_feed_(start_)
  {
  }

  // Next byte of the body, -1 at its end.
  int read()
  {
    if (pos_ == len_ && !fill())
    {
      return -1;
    }
    return static_cast<unsigned char>(buf_[pos_++]);
  }

  // Up to `n` next bytes into `out`; fewer only at the end of the body.
  size_t readBytes(char *out, size_t n)
  {
    size_t done = 0;
    while (done < n && (pos_ < len_ || fill()))
    {
      const size_t take = (len_ - pos_) < (n - done) ? (len_ - pos_) : (n - done);
      std::memcpy(out + done, buf_ + pos_, take);
      pos_ += take;
      done += take;
    }
    return done;
  }

  bool stopped() const
  {
    return stopped_;
  }
  bool timed_out() const
  {
    return timed_out_;
  }
  bool lost() const
  {
    return lost_;
  }

private:
  // Receives the next piece of the body into the buffer and feeds the request watchdog for it; false at the end of the
  // body, on a stop, a lost connection, after cfg::kHttpBodyRecvRetries timeouts in a row, when another wait would
  // reach the request watchdog or when the whole-body deadline passed before the body ended (A2-05).
  bool fill()
  {
    uint32_t timeouts = 0;
    while (left_ > 0 && !stopped_ && !lost_ && !timed_out_)
    {
      const int r = httpd_req_recv(req_, buf_, left_ < cap_ ? left_ : cap_);
      const bool late = web_body::deadline_passed(start_, now_ms(), deadline_);
      if (r == HTTPD_SOCK_ERR_TIMEOUT || (r > 0 && late && static_cast<size_t>(r) < left_))
      {
        ++timeouts;
        timed_out_ = timeouts > cfg::kHttpBodyRecvRetries || late || body_stall_ends(last_feed_, timeouts);
        continue;
      }
      if (r <= 0)
      {
        lost_ = true;
        break;
      }
      supervisor::feed_request();
      last_feed_ = now_ms();
      left_ -= static_cast<size_t>(r);
      pos_ = 0;
      len_ = static_cast<size_t>(r);
      // The observer judges the piece before the parser reads it; a stop drops it.
      stopped_ = observe_ != nullptr && observe_(ctx_, buf_, len_);
      return !stopped_;
    }
    return false;
  }

  httpd_req_t *req_;
  char *buf_;
  size_t cap_;
  size_t left_;
  size_t pos_ = 0;
  size_t len_ = 0;
  BodyObserver observe_;
  void *ctx_;
  uint32_t start_;
  uint32_t deadline_;
  uint32_t last_feed_;
  bool stopped_ = false;
  bool timed_out_ = false;
  bool lost_ = false;
};
} // namespace

// Streams the body through BodyStream into the filtered parse; the reader's state decides a cut-short parse.
StreamRead read_json_stream(httpd_req_t *req, JsonDocument &doc, const JsonDocument &filter, size_t max_body,
                            BodyObserver observe, void *ctx)
{
  if (req->content_len >= max_body)
  {
    drop_unread_body(req);
    return StreamRead::TooBig;
  }
  char buf[cfg::kHttpStreamChunkBytes];
  BodyStream body(req, buf, sizeof buf, observe, ctx);
  const DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (body.stopped())
  {
    return StreamRead::Stopped;
  }
  if (body.lost())
  {
    return StreamRead::Lost;
  }
  if (body.timed_out())
  {
    return StreamRead::Timeout;
  }
  switch (web_body::parse_result(err))
  {
  case web_body::Parse::BadJson: return StreamRead::BadJson;
  case web_body::Parse::NoMemory: return StreamRead::NoMemory;
  case web_body::Parse::Ok: break;
  }
  return doc.is<JsonObject>() ? StreamRead::Ok : StreamRead::NotObject;
}

// The replies of read_json()/read_body() for the same failures.
esp_err_t send_stream_error(httpd_req_t *req, StreamRead result)
{
  switch (result)
  {
  case StreamRead::TooBig: return send_error(req, 413, "zbyt duże zapytanie");
  case StreamRead::BadJson: return send_error(req, 400, "niepoprawny JSON");
  case StreamRead::NotObject: return send_error(req, 400, "oczekiwany obiekt JSON");
  case StreamRead::Timeout: return send_error(req, 400, "przekroczony czas odbioru danych");
  case StreamRead::NoMemory: send_parse_no_memory(req); return ESP_OK;
  case StreamRead::Ok:
  case StreamRead::Stopped:
  case StreamRead::Lost: break;
  }
  return ESP_OK;
}

// read_json() with the default body limit cfg::kHttpMaxJsonBody.
bool read_json(httpd_req_t *req, JsonDocument &doc)
{
  return read_json(req, doc, cfg::kHttpMaxJsonBody);
}

// Query parameter `name` as a decimal number; missing or malformed → `def`.
uint32_t query_u32(httpd_req_t *req, const char *name, uint32_t def)
{
  char query[128];
  char value[16];
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, name, value, sizeof(value)) != ESP_OK)
  {
    return def;
  }
  char *end = nullptr;
  const unsigned long v = std::strtoul(value, &end, 10);
  return (end != value && *end == '\0') ? static_cast<uint32_t>(v) : def;
}

// true = query parameter `name` is a non-zero number.
bool query_flag(httpd_req_t *req, const char *name)
{
  return query_u32(req, name, 0) != 0;
}

namespace
{
// Handlers of the registered routes; each route's user_ctx points at its entry, the route itself runs
// tracked_handler (Z-584 session activity).  Written only by the task that starts the server, before it serves.
using Handler = esp_err_t (*)(httpd_req_t *);
Handler s_handlers[cfg::kHttpMaxUriHandlers] = {};
// Path (a literal of the registering code) and method of each route, and the largest internal-RAM drop of one of its
// requests since boot (Z-743, GET /api/memory "web_replies").  Paths and methods are written at registration only;
// the peaks and the sampler by the httpd task only.
const char *s_uris[cfg::kHttpMaxUriHandlers] = {};
std::uint8_t s_methods[cfg::kHttpMaxUriHandlers] = {};
std::uint32_t s_peaks[cfg::kHttpMaxUriHandlers] = {};
web_load::ReplyPeak s_reply_peak;
// Heap of the reply peaks: the internal RAM the replies, lwIP and the low-memory restart share.
constexpr std::uint32_t kPeakCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

// Idle floor pacer of the httpd task and the count of state-changing requests (Z-726).  httpd task only.
web_load::IdlePacer s_pacer;
std::uint32_t s_generation = 0;

// Idle floor pacing after a request (Z-726): sleeps the pause web_load computes from the idle time of this task's
// core over the last window, so back-to-back clients leave cfg::kHttpIdleMinPermille of the core to the tasks of lower
// priority and its watched idle task.  httpd task (pinned, cfg::kHttpdCore).
void pace_after_request()
{
  const web_load::PaceConfig pace{cfg::kHttpIdleMinPermille, cfg::kHttpPaceWindowMs * 1000u, cfg::kHttpPaceMaxPauseMs};
  const BaseType_t core = xPortGetCoreID();
  const std::uint32_t pause = s_pacer.step(static_cast<std::uint64_t>(esp_timer_get_time()),
                                           static_cast<std::uint32_t>(ulTaskGetIdleRunTimeCounterForCore(core)), pace);
  if (pause > 0)
  {
    vTaskDelay(pdMS_TO_TICKS(pause));
  }
}

// Every route: notes the start and end of the request of its session (LRU of the TFTP window, Z-584) around the
// route's own handler, holds the large-work flag meanwhile (core/mem_busy: the MQTT start check waits, Z-742),
// runs the DNS-rebinding guard first (host_guard: a foreign Host never reaches the handler, op. 2026-11-06), then the
// setup gate (web/auth.h setup_gate: no /api/ read before the first password, since 0.9.30),
// records the request's internal-RAM peak for its route (Z-743), counts a state-changing request (any method but GET)
// for the /api/status reply cache and paces the server after it (Z-726).  Every route runs under a watchdog guard
// (Z-895; the "http_" prefix counts its expiry against the web server): a handler that hangs without its own guard
// fires the task watchdog; a handler's own guard feeds this one too (WdtRequestGuard::feed).  A reply cut because its
// client stalled closes the session whatever the handler returned (Z-232).  httpd task.
esp_err_t tracked_handler(httpd_req_t *req)
{
  const Handler *slot = static_cast<const Handler *>(req->user_ctx);
  const Handler handler = *slot;
  const int fd = httpd_req_to_sockfd(req);
  note_session_request(fd, true);
  esp_err_t result = ESP_OK;
  {
    const supervisor::WdtRequestGuard wdt("http_route");
    const mem_busy::Scope busy;
    s_reply_peak.begin(static_cast<std::uint32_t>(heap_caps_get_free_size(kPeakCaps)));
    if (host_guard(req, result) && setup_gate(req, result))
    {
      result = handler(req);
    }
    note_reply_free();
    const std::uint32_t peak = s_reply_peak.end();
    std::uint32_t &kept = s_peaks[slot - s_handlers];
    kept = peak > kept ? peak : kept;
  }
  if (reply_send_stalled(fd))
  {
    result = ESP_FAIL;
  }
  note_session_request(fd, false);
  if (req->method != HTTP_GET)
  {
    ++s_generation;
  }
  pace_after_request();
  return result;
}

// Successful registrations since boot; written and read only by the task that starts the server.
std::uint8_t s_routes_registered = 0;
// Routes left out for the web mode of the crash escalation (same task as s_routes_registered).
std::uint8_t s_routes_skipped = 0;
} // namespace

// Registers one route and logs a refused registration; counts the successful ones.
bool register_route(httpd_handle_t server, const httpd_uri_t &route)
{
  if (!crash_escalation::web_route_allowed(supervisor::web_mode(), route.uri))
  {
    ++s_routes_skipped;
    return false;
  }
  if (s_routes_registered >= cfg::kHttpMaxUriHandlers || route.handler == nullptr)
  {
    LOGE(kTag, "route %s not registered: no handler slot", route.uri);
    return false;
  }
  // The route runs through tracked_handler with its own handler in user_ctx (no route uses user_ctx itself).
  s_handlers[s_routes_registered] = route.handler;
  s_uris[s_routes_registered] = route.uri;
  s_methods[s_routes_registered] = static_cast<std::uint8_t>(route.method);
  httpd_uri_t tracked = route;
  tracked.handler = tracked_handler;
  tracked.user_ctx = &s_handlers[s_routes_registered];
  // The WebSocket route of the status push keeps its own handler: its client frames are no requests (no state change
  // count, no pacing, no session activity; ws_push.cpp has its own watchdog guard).
  if constexpr (kWsPush.enabled)
  {
    if (route.is_websocket)
    {
      tracked.handler = route.handler;
      tracked.user_ctx = route.user_ctx;
    }
  }
  const esp_err_t err = httpd_register_uri_handler(server, &tracked);
  if (err != ESP_OK)
  {
    LOGE(kTag, "route %s %s not registered: %s", http_method_str(static_cast<enum http_method>(route.method)),
         route.uri, esp_err_to_name(err));
    return false;
  }
  ++s_routes_registered;
  return true;
}

// Returns the number of successful registrations since boot.
std::uint8_t registered_routes()
{
  return s_routes_registered;
}

// Returns the number of routes left out for the web mode since boot.
std::uint8_t skipped_routes()
{
  return s_routes_skipped;
}

// Requests with a method other than GET since boot.
std::uint32_t state_generation()
{
  return s_generation;
}

// Requests followed by an idle floor pause since boot.
std::uint32_t paced_requests()
{
  return s_pacer.paced();
}

// One sample of the internal free RAM for the peak of the running request.
void note_reply_free()
{
  s_reply_peak.note(static_cast<std::uint32_t>(heap_caps_get_free_size(kPeakCaps)));
}

// Route `index` in registration order with its largest request peak; false past the registered routes.
bool route_peak(std::size_t index, RoutePeak &out)
{
  if (index >= s_routes_registered)
  {
    return false;
  }
  out.uri = s_uris[index];
  out.method = http_method_str(static_cast<enum http_method>(s_methods[index]));
  out.peak = s_peaks[index];
  return true;
}

} // namespace web
