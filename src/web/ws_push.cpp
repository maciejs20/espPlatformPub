// WebSocket push of the device status (ws_push.h, operator 2026-11-02, docs/contract.md section 16): the route
// GET /api/ws with its handshake checks (product switch, Origin, client cap), the client frames (ping answered, close
// answered, the rest ignored: no state change over the socket), and the work items of the web server task that push
// the product's status document to every client, ping silent clients, drop dead and slow ones, and close every client
// on request.  Decisions in lib/web/web_ws_push; frames go out through the bounded send (reply_send_whole()), never
// through httpd_ws_send_frame_async(), whose single send of the header and of the payload does not resend the rest
// of a partial write.
//
// The refusal is a close frame after the 101 answer: the SDK has no pre-handshake hook
// (CONFIG_HTTPD_WS_PRE_HANDSHAKE_CB_SUPPORT is not set in the package), so the server answers the upgrade before the
// handler runs.
//
// Threads: the client table, the log flags and every send belong to the web server task; the app loop reads the
// client count and owns the push clock (ws_push_step()); the flags between them are SRAM atomics.

#include "web/ws_push.h"

#include <esp_http_server.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "web/http_server.h"
#include "web/http_util.h"
#include "web/reply_send.h"
#include "web/routes.h"
#include "ws_push_rules.h"

static_assert(!web::kWsPush.enabled ||
                  ws_push::cap_fits(web::kWsPush.max_clients, cfg::kHttpMaxOpenSockets,
                                    cfg::kSocketPlan.http_clients_tftp),
              "kWsPush.max_clients leaves too few web client sessions (ws_push::cap_fits)");
static_assert(!web::kWsPush.enabled || (web::kWsPush.push_interval_ms > 0 && web::kWsPush.max_payload_bytes > 0 &&
                                        web::kWsPush.ping_ms > 0 && web::kWsPush.timeout_ms > web::kWsPush.ping_ms),
              "kWsPush needs an interval, a payload size, a ping time and a timeout above it");

namespace web
{
namespace
{

constexpr const char *kTag = "ws";
// The route's request as a label: its uri is the route path, and a capture reply names itself with it in its failure
// logs (JsonReply reads only the uri).  Never sent to.
constexpr httpd_req_t kRoute{.handle = nullptr, .method = HTTP_GET, .uri = "/api/ws"};
// Header buffers of the handshake check: Origin is a scheme and a Host value (kHostBytes); a longer one is never the
// page's own, so a cut one is refused.
constexpr std::size_t kHostBytes = 64;
constexpr std::size_t kOriginBytes = sizeof("https://") + kHostBytes;
constexpr std::size_t kFetchSiteBytes = 16;

// Clients (web server task only).
ws_push::Client s_places[kWsPush.max_clients > 0 ? kWsPush.max_clients : 1];
ws_push::ClientTable s_clients(s_places, kWsPush.max_clients);
ws_push::EventLog s_log;
// Client count for the app loop and the status (web server task writes).
std::atomic<std::uint8_t> s_count{0};
// A client joined since the last push (web server task sets, app loop takes).
std::atomic<bool> s_joined{false};
// A push work item is queued (app loop sets, the work item clears), a close-all item is queued (any task sets).
std::atomic<bool> s_queued{false};
std::atomic<bool> s_close_queued{false};
// Push clock of the app loop.
bool s_pushed = false;
std::uint32_t s_last_push_ms = 0;

// English name of an event kind for the log.
const char *event_name(ws_push::Event e)
{
  switch (e)
  {
  case ws_push::Event::Disabled:
    return "push switched off";
  case ws_push::Event::CrossOrigin:
    return "foreign or missing Origin";
  case ws_push::Event::Full:
    return "every client place taken";
  case ws_push::Event::TooBig:
    return "client frame too big";
  case ws_push::Event::Stalled:
    return "client takes no data";
  case ws_push::Event::Dead:
    return "no answer to ping";
  case ws_push::Event::SendFailed:
    return "socket error";
  case ws_push::Event::BuildFailed:
    return "status document not built";
  case ws_push::Event::Count:
    break;
  }
  return "?";
}

// Logs the first event of kind `e` (until its kind is cleared) with the socket it concerns.
void log_once(ws_push::Event e, int fd)
{
  if (s_log.first(e))
  {
    LOGW(kTag, "client fd %d: %s", fd, event_name(e));
  }
}

// Sends one whole frame (header, then `len` payload bytes) on `fd` within one send limit.
WholeSend send_frame(int fd, std::uint8_t opcode, const char *payload, std::size_t len)
{
  std::uint8_t header[ws_push::kHeaderMax];
  const std::size_t header_len = ws_push::frame_header(opcode, len, header);
  const std::uint32_t started = reply_send_now_ms();
  WholeSend r = reply_send_whole(fd, reinterpret_cast<const char *>(header), header_len, started);
  if (r == WholeSend::Sent && len > 0)
  {
    r = reply_send_whole(fd, payload, len, started);
  }
  return r;
}

// Sends a close frame with `code` (best effort: the session closes anyway).
void send_close(int fd, std::uint16_t code)
{
  const char payload[2] = {static_cast<char>(code >> 8), static_cast<char>(code & 0xFF)};
  (void)send_frame(fd, ws_push::kOpClose, payload, sizeof payload);
}

// Removes the client of `fd` from the table and publishes the count.
void forget_client(int fd)
{
  if (s_clients.remove(fd))
  {
    s_count.store(s_clients.count(), std::memory_order_relaxed);
  }
}

// Drops the client of `fd` for `why` (logged once per kind): out of the table, its session closed by the server.
void drop_client(int fd, ws_push::Event why)
{
  log_once(why, fd);
  forget_client(fd);
  (void)close_session(fd);
}

// Reads the header `name` of `req` into `buf`; nullptr when it is missing or longer than the buffer.
const char *header_or_null(httpd_req_t *req, const char *name, char *buf, std::size_t size)
{
  if (httpd_req_get_hdr_value_len(req, name) == 0)
  {
    return nullptr;
  }
  return httpd_req_get_hdr_value_str(req, name, buf, size) == ESP_OK ? buf : nullptr;
}

// The handshake of a new client (the 101 is already sent): admitted, or refused with a close frame and ESP_FAIL, which
// makes the server close the session.  Refusals logged once per kind.
esp_err_t handshake(httpd_req_t *req, int fd)
{
  if (!allow_read(req))
  {
    // The product's read gate (http_util.h): the upgrade is already answered, so the refusal is a close frame.
    LOGD(kTag, "client fd %d refused by the read gate", fd);
    send_close(fd, ws_push::kClosePolicy);
    return ESP_FAIL;
  }
  if (host_verdict(req) != captive::HostVerdict::Allow)
  {
    // DNS-rebinding guard (op. 2026-11-06): a foreign Host; the upgrade is already answered, so a close frame.
    LOGD(kTag, "client fd %d refused: foreign Host", fd);
    send_close(fd, ws_push::kClosePolicy);
    return ESP_FAIL;
  }
  char origin[kOriginBytes];
  char host[kHostBytes];
  char site[kFetchSiteBytes];
  const bool origin_ok = ws_push::origin_allowed(header_or_null(req, "Origin", origin, sizeof origin),
                                                 header_or_null(req, "Host", host, sizeof host),
                                                 header_or_null(req, "Sec-Fetch-Site", site, sizeof site));
  const ws_push::Handshake verdict =
      ws_push::handshake(ws_push_enabled(), origin_ok, s_clients.count(), kWsPush.max_clients);
  if (verdict != ws_push::Handshake::Accept)
  {
    const ws_push::Event kind = verdict == ws_push::Handshake::Disabled      ? ws_push::Event::Disabled
                                : verdict == ws_push::Handshake::CrossOrigin ? ws_push::Event::CrossOrigin
                                                                             : ws_push::Event::Full;
    log_once(kind, fd);
    send_close(fd, ws_push::close_code(verdict));
    return ESP_FAIL;
  }
  if (!s_clients.add(fd, reply_send_now_ms()))
  {
    log_once(ws_push::Event::Full, fd);
    send_close(fd, ws_push::kCloseTryLater);
    return ESP_FAIL;
  }
  note_session_websocket(fd);
  s_count.store(s_clients.count(), std::memory_order_relaxed);
  s_joined.store(true, std::memory_order_relaxed);
  s_log.clear_refusals();
  LOGD(kTag, "client fd %d connected (%u of %u)", fd, static_cast<unsigned>(s_clients.count()),
       static_cast<unsigned>(kWsPush.max_clients));
  return ESP_OK;
}

// One frame from a client: its header first (the size limit before any payload is read), then the payload into a
// stack buffer of the control frame size; a ping is answered with a pong, a close with a close (the server then closes
// the session), anything else only proves the client alive.
esp_err_t client_frame(httpd_req_t *req, int fd)
{
  httpd_ws_frame_t frame{};
  if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK)
  {
    forget_client(fd);
    return ESP_FAIL;
  }
  const ws_push::ClientFrame action = ws_push::client_frame(static_cast<std::uint8_t>(frame.type), frame.len);
  if (action == ws_push::ClientFrame::TooBig)
  {
    log_once(ws_push::Event::TooBig, fd);
    forget_client(fd);
    send_close(fd, ws_push::kCloseTooBig);
    return ESP_FAIL;
  }
  std::uint8_t payload[ws_push::kClientFrameMax];
  frame.payload = payload;
  if (frame.len > 0 && httpd_ws_recv_frame(req, &frame, sizeof payload) != ESP_OK)
  {
    forget_client(fd);
    return ESP_FAIL;
  }
  s_clients.seen(fd, reply_send_now_ms());
  switch (action)
  {
  case ws_push::ClientFrame::Pong:
    if (send_frame(fd, ws_push::kOpPong, reinterpret_cast<const char *>(payload), frame.len) != WholeSend::Sent)
    {
      forget_client(fd);
      return ESP_FAIL;
    }
    return ESP_OK;
  case ws_push::ClientFrame::Close:
    forget_client(fd);
    send_close(fd, frame.len >= 2 ? static_cast<std::uint16_t>((payload[0] << 8) | payload[1])
                                  : ws_push::kCloseGoingAway);
    return ESP_OK;
  case ws_push::ClientFrame::Ignore:
  case ws_push::ClientFrame::TooBig:
    break;
  }
  return ESP_OK;
}

// GET /api/ws, registered without the route trampoline (register_route): a client frame is no request, so it neither
// counts as a state change, nor is paced, nor moves the session's HTTP activity.  The handshake comes with method GET,
// a later frame without it.  Its own watchdog guard covers both.
esp_err_t handle_ws(httpd_req_t *req)
{
  const supervisor::WdtRequestGuard wdt("http_ws");
  const int fd = httpd_req_to_sockfd(req);
  if (req->method == HTTP_GET)
  {
    return handshake(req, fd);
  }
  return client_frame(req, fd);
}

// Closes every client with code 1001.  Web server task.
void close_all_now()
{
  for (std::uint8_t i = 0; i < s_clients.capacity(); ++i)
  {
    const int fd = s_clients.place(i).fd;
    if (fd < 0)
    {
      continue;
    }
    send_close(fd, ws_push::kCloseGoingAway);
    forget_client(fd);
    (void)close_session(fd);
  }
}

// Pings the silent clients and drops the dead ones; `wdt` is fed before each client, and a client without room for
// the ping is dropped at once, so no two waits run unfed in a row.  Web server task.
void check_liveness(std::uint32_t now, supervisor::WdtRequestGuard &wdt)
{
  for (std::uint8_t i = 0; i < s_clients.capacity(); ++i)
  {
    ws_push::Client &c = s_clients.place(i);
    if (c.fd < 0)
    {
      continue;
    }
    const int fd = c.fd;
    switch (ws_push::liveness(c, now, kWsPush.ping_ms, kWsPush.timeout_ms))
    {
    case ws_push::Liveness::Drop:
      drop_client(fd, ws_push::Event::Dead);
      break;
    case ws_push::Liveness::Ping:
      ws_push::note_ping(c, now);
      wdt.feed();
      if (!reply_send_room(fd) || send_frame(fd, ws_push::kOpPing, nullptr, 0) != WholeSend::Sent)
      {
        drop_client(fd, ws_push::Event::Stalled);
      }
      break;
    case ws_push::Liveness::Alive:
      break;
    }
  }
}

// Sends the document to the client of `fd`; a client whose earlier frame still fills its send buffer, or that takes
// nothing within the send limit, is dropped as slow, a socket error drops it too.  true when it got the frame.
bool push_to(int fd, const char *text, std::size_t len)
{
  if (!reply_send_room(fd))
  {
    drop_client(fd, ws_push::Event::Stalled);
    return false;
  }
  switch (send_frame(fd, ws_push::kOpText, text, len))
  {
  case WholeSend::Sent:
    return true;
  case WholeSend::Stalled:
    drop_client(fd, ws_push::Event::Stalled);
    return false;
  case WholeSend::Failed:
    drop_client(fd, ws_push::Event::SendFailed);
    return false;
  }
  return false;
}

// The push work item (web server task): the switch first (off: every client closed), then the liveness of the
// clients, then one build of the product's status document (only with a client left) and one frame to each client.
// Its own watchdog guard is fed before every client; one client waits at most the send limit, below the watchdog.
void push_work(void *)
{
  s_queued.store(false, std::memory_order_relaxed);
  if (!ws_push_enabled())
  {
    if (s_clients.count() > 0)
    {
      log_once(ws_push::Event::Disabled, -1);
      close_all_now();
    }
    return;
  }
  if (s_clients.count() == 0)
  {
    return;
  }
  supervisor::WdtRequestGuard wdt("http_ws");
  check_liveness(reply_send_now_ms(), wdt);
  if (s_clients.count() == 0)
  {
    return;
  }
  JsonReply reply(JsonReply::Capture{}, &kRoute, kWsPush.max_payload_bytes);
  ws_push_status(reply);
  psram::Array<char> text;
  std::size_t len = 0;
  if (!reply.finish_capture() || !reply.take_copy(text, len))
  {
    log_once(ws_push::Event::BuildFailed, -1);
    return;
  }
  bool every = true;
  for (std::uint8_t i = 0; i < s_clients.capacity(); ++i)
  {
    const int fd = s_clients.place(i).fd;
    if (fd < 0)
    {
      continue;
    }
    wdt.feed();
    every = push_to(fd, text.get(), len) && every;
  }
  if (every)
  {
    s_log.clear_drops();
  }
}

// The close-all work item (web server task).
void close_all_work(void *)
{
  s_close_queued.store(false, std::memory_order_relaxed);
  close_all_now();
}

} // namespace

// See routes.h: the route with the server's own WebSocket handshake and every client frame passed to the handler
// (ping, pong and close included, so a pong never stays half read in the socket).
void register_ws_push(httpd_handle_t server)
{
  httpd_uri_t route{};
  route.uri = kRoute.uri;
  route.method = HTTP_GET;
  route.handler = handle_ws;
  route.user_ctx = nullptr;
  route.is_websocket = true;
  route.handle_ws_control_frames = true;
  route.supported_subprotocol = nullptr;
  register_route(server, route);
}

// See ws_push.h.
void ws_push_step(std::uint32_t now_ms)
{
  if (!ws_push::push_due(s_count.load(std::memory_order_relaxed), s_queued.load(std::memory_order_relaxed),
                         s_joined.load(std::memory_order_relaxed), s_pushed, now_ms, s_last_push_ms,
                         kWsPush.push_interval_ms))
  {
    return;
  }
  s_joined.store(false, std::memory_order_relaxed);
  s_queued.store(true, std::memory_order_relaxed);
  s_pushed = true;
  s_last_push_ms = now_ms;
  if (!queue_httpd_work(&push_work, nullptr))
  {
    s_queued.store(false, std::memory_order_relaxed);
  }
}

// See ws_push.h.
void ws_push_close_all()
{
  if (s_close_queued.exchange(true, std::memory_order_relaxed))
  {
    return;
  }
  if (!queue_httpd_work(&close_all_work, nullptr))
  {
    s_close_queued.store(false, std::memory_order_relaxed);
  }
}

// See ws_push.h.
std::uint8_t ws_push_clients()
{
  return s_count.load(std::memory_order_relaxed);
}

// See ws_push.h.
void ws_push_forget(int fd)
{
  forget_client(fd);
}

} // namespace web
