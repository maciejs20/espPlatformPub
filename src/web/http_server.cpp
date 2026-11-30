// HTTP server of the panel (esp_http_server): start with the limits from app_config.h, registration
// of every API route (routes.h) and the embedded page files with the configuration portal redirect, and the client
// limit of the lwIP socket budget (TFTP hand-over, core/sockets.h).  With the status push (web::kWsPush.enabled) the
// WebSocket sessions are kept out of every session close for room, idleness or the limit (operator 2026-11-02).

#include "web/http_server.h"

// Arduino first: its IPAddress.h declares INADDR_NONE, which lwip/sockets.h defines as a macro.
#include <Arduino.h>
#include <esp_http_server.h>
#include <esp_heap_caps.h>

#include <esp_timer.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <unistd.h>

#include "app/app_config.h"
#include "asset_cache.h"
#include "bsp/board.h"
#include "socket_budget.h"
#include "captive_host.h"
#include "web_ap_diag.h"
#include "web_http_error.h"
#include "web_http_status.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "web/http_util.h"
#include "web/reply_send.h"
#include "web/routes.h"
#include "web/web_assets.h"
#include "web/ws_push.h"

static_assert(web::kRouteCount + cfg::kHttpUriSpare <= cfg::kHttpMaxUriHandlers,
              "kHttpMaxUriHandlers has no room for the routes and the spare slots");

namespace web
{

namespace
{

constexpr const char *kTag = "http";
httpd_handle_t s_server = nullptr;
// Time (ms since start) of the last close request for sessions above the limit; app loop only.  The close runs later
// in the httpd task, so a new request waits cfg::kHttpTrimRetryMs instead of asking again every loop pass.
std::uint32_t s_trim_at = 0;
bool s_trim_sent = false;
// Time of the last liveness probe of the OTA confirmation (Z-896); app loop only.
std::uint32_t s_probe_at = 0;
bool s_probe_sent = false;
// Activity of the open client sessions (Z-584): written and read by the httpd task only (on_open, on_close and the
// route trampoline), one entry per possible client socket.
socket_budget::HttpSession s_sessions[cfg::kHttpMaxOpenSockets];
// The same activity for the app loop, which checks the deadlines while the httpd task may be stuck in a slow client
// (Z-894): httpd task writes, app loop reads and (after a shutdown) restarts the time; SRAM atomics.
struct SessionWatch
{
  std::atomic<int> fd{-1};
  std::atomic<std::uint32_t> last_ms{0};
  std::atomic<bool> busy{false};
};
SessionWatch s_session_watch[cfg::kHttpMaxOpenSockets];
// Sessions closed by on_open for a new one in the TFTP window whose close has not run yet: the app loop's
// apply_client_limit() does not close another one for them.  httpd task writes, app loop reads (SRAM atomic).
std::atomic<std::uint8_t> s_lru_closing{0};
// fd of each pending LRU close (httpd task only), so on_close knows which close was one of them.
struct LruClose
{
  int fd = -1;
};
LruClose s_lru_fds[cfg::kHttpMaxOpenSockets];
// WebSocket sessions of the status push, parallel to s_sessions (httpd task only) and to s_session_watch (httpd task
// writes, app loop reads; SRAM atomics).  Referenced only under `if constexpr (kWsPush.enabled)`.
bool s_websocket[cfg::kHttpMaxOpenSockets] = {};
std::atomic<bool> s_watch_websocket[cfg::kHttpMaxOpenSockets] = {};

// Milliseconds since start (esp_timer), the clock of the session activity.
std::uint32_t now_ms()
{
  return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

// Publishes the activity entry at index `i` of s_sessions for the app loop: a freed entry stores its fd (-1) first, a
// live one last, so the app loop, which reads the fd first, never pairs an old fd with a new time.  httpd task.
void publish_session(std::size_t i)
{
  const socket_budget::HttpSession &s = s_sessions[i];
  if (s.fd < 0)
  {
    s_session_watch[i].fd.store(s.fd);
  }
  s_session_watch[i].last_ms.store(s.last_ms);
  s_session_watch[i].busy.store(s.busy);
  s_session_watch[i].fd.store(s.fd);
}

// Sets the WebSocket mark of entry `i` of s_sessions and publishes it for the app loop.  httpd task.
void set_websocket(std::size_t i, bool on)
{
  s_websocket[i] = on;
  s_watch_websocket[i].store(on);
}

// Moves every WebSocket session to the top of the server's LRU order (httpd_sess_update_lru_counter): called when a
// session opens and when a request ends, each before the server counts that session itself, so at every accept every
// plain session but the last one served is older than every WebSocket session, and with two plain sessions or more
// (ws_push::cap_fits()) the server's own purge of a full table takes a plain one.  httpd task.
void raise_websockets()
{
  for (std::size_t i = 0; i < cfg::kHttpMaxOpenSockets; ++i)
  {
    if (s_websocket[i] && s_sessions[i].fd >= 0)
    {
      (void)httpd_sess_update_lru_counter(s_server, s_sessions[i].fd);
    }
  }
}

// Index of `slot` in s_sessions.  httpd task.
std::size_t session_index(const socket_budget::HttpSession *slot)
{
  return static_cast<std::size_t>(slot - s_sessions);
}

// The activity entry of `fd`, or nullptr.  httpd task.
socket_budget::HttpSession *session_of(int fd)
{
  for (socket_budget::HttpSession &s : s_sessions)
  {
    if (s.fd == fd)
    {
      return &s;
    }
  }
  return nullptr;
}

// Shuts the socket of every overdue session (Z-894): httpd_sess_trigger_close would wait for the very task the slow
// client holds, while a shutdown ends its blocked read at once and the server closes the session itself.  The web
// server publishes a freed entry before it closes the socket (on_close), and the fd is read again right before the
// shutdown, so an fd number reused by another service (MQTT, HomeKit, portal) is not shut.  App loop.
void shut_overdue_sessions()
{
  const std::uint32_t now = now_ms();
  for (SessionWatch &w : s_session_watch)
  {
    const socket_budget::HttpSession s{w.fd.load(), w.last_ms.load(), w.busy.load()};
    bool overdue = false;
    if constexpr (kWsPush.enabled)
    {
      const bool websocket = s_watch_websocket[&w - s_session_watch].load();
      overdue = socket_budget::session_overdue(s, websocket, now, cfg::kHttpSessionIdleLimitMs,
                                               cfg::kHttpSessionBusyLimitMs);
    }
    else
    {
      overdue = socket_budget::session_overdue(s, now, cfg::kHttpSessionIdleLimitMs, cfg::kHttpSessionBusyLimitMs);
    }
    if (!overdue)
    {
      continue;
    }
    // The time starts again, so a session the server has not closed yet is shut once per limit, not every loop pass.
    w.last_ms.store(now);
    if (w.fd.load() != s.fd)
    {
      continue; // closed (and maybe reused) since the load
    }
    // A done shutdown is routine (an idle browser connection) and not logged (operator 2026-11-17); a failed one is.
    if (shutdown(s.fd, SHUT_RDWR) != 0)
    {
      LOGW(kTag, "overdue client fd %d: shutdown errno %d", s.fd, errno);
    }
  }
}

// Remembers a pending LRU close of `fd` (httpd task).
void note_lru_close(int fd)
{
  for (LruClose &slot : s_lru_fds)
  {
    if (slot.fd < 0)
    {
      slot.fd = fd;
      s_lru_closing.fetch_add(1);
      return;
    }
  }
}

// A session above the client limit of the TFTP window (Z-584, operator 2026-10-18): the least recently used idle
// other session is closed (httpd_sess_trigger_close, run later in this task) and the new one stays; true when a close
// was requested.  The new socket is already accepted, so the lwIP count does not grow beyond what accept took; it is
// one above the plan only until the close runs.  httpd task.
bool make_room_for(int new_fd)
{
  int victim = -1;
  if constexpr (kWsPush.enabled)
  {
    victim = socket_budget::lru_idle_session_of(s_sessions, s_websocket, cfg::kHttpMaxOpenSockets, new_fd, now_ms());
  }
  else
  {
    victim = socket_budget::lru_idle_session(s_sessions, cfg::kHttpMaxOpenSockets, new_fd, now_ms());
  }
  if (victim < 0)
  {
    return false;
  }
  const esp_err_t err = httpd_sess_trigger_close(s_server, victim);
  if (err != ESP_OK)
  {
    LOGW(kTag, "close of idle client fd %d: %s", victim, esp_err_to_name(err));
    return false;
  }
  note_lru_close(victim);
  // Marked busy until its close runs, so a further new session does not pick it again.
  socket_budget::HttpSession *slot = session_of(victim);
  if (slot != nullptr)
  {
    slot->busy = true;
    publish_session(session_index(slot));
  }
  LOGI(kTag, "idle client fd %d closed for new client fd %d (TFTP window)", victim, new_fd);
  return true;
}

// A longer Host header is certainly not the panel's own name (address or hostname, kHostnameMax).
constexpr size_t kHostHeaderMax = 64;
// Set once a foreign Host was refused (logged once per boot, not per request of a rebinding page).  httpd task.
std::atomic<bool> s_host_refused_logged{false};

// Reads the IPv4 address and port of socket `fd`: its own end (`peer` false, getsockname) or the client's (`peer`
// true, getpeername); an IPv4-mapped IPv6 address too, as the server's socket may be IPv6.  Returns false when it
// cannot be read or is not IPv4.  httpd task.
bool socket_ipv4(int fd, bool peer, ap_diag::Peer &out)
{
  sockaddr_storage addr{};
  socklen_t addr_len = sizeof addr;
  sockaddr *const sa = reinterpret_cast<sockaddr *>(&addr);
  if ((peer ? getpeername(fd, sa, &addr_len) : getsockname(fd, sa, &addr_len)) != 0)
  {
    return false;
  }
  const std::uint8_t *b = nullptr;
  std::uint16_t port_be = 0;
  if (addr.ss_family == AF_INET)
  {
    const sockaddr_in *v4 = reinterpret_cast<const sockaddr_in *>(&addr);
    b = reinterpret_cast<const std::uint8_t *>(&v4->sin_addr.s_addr);
    port_be = v4->sin_port;
  }
#if CONFIG_LWIP_IPV6
  else if (addr.ss_family == AF_INET6)
  {
    const sockaddr_in6 *in6 = reinterpret_cast<const sockaddr_in6 *>(&addr);
    const std::uint8_t *v6 = in6->sin6_addr.s6_addr;
    static constexpr std::uint8_t kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (std::memcmp(v6, kMapped, sizeof kMapped) == 0)
    {
      b = v6 + sizeof kMapped;
      port_be = in6->sin6_port;
    }
  }
#endif
  if (b == nullptr)
  {
    return false;
  }
  std::memcpy(out.ip, b, sizeof out.ip);
  out.port = ntohs(port_be);
  return true;
}

// Writes the local IPv4 address of socket `fd` as dotted text into `out`; empty when it cannot be read.  httpd task.
void local_address(int fd, char *out, size_t len)
{
  out[0] = '\0';
  ap_diag::Peer own;
  if (socket_ipv4(fd, false, own))
  {
    snprintf(out, len, "%u.%u.%u.%u", own.ip[0], own.ip[1], own.ip[2], own.ip[3]);
  }
}

// True when the request with socket `fd` arrived on the configuration AP (its local address is the AP address of
// `st`).  The AP exists only on a board with Wi-Fi: elsewhere false and the check is not built (op. 2026-10-23).
// httpd task.
bool on_config_ap([[maybe_unused]] int fd, [[maybe_unused]] const net::Status &st)
{
  if constexpr (board::kFeatures.wifi)
  {
    if (!st.ap_active || st.ap_ip[0] == '\0')
    {
      return false;
    }
    char local[sizeof st.ap_ip];
    local_address(fd, local, sizeof local);
    return captive::arrived_on_ap(local, st.ap_ip);
  }
  else
  {
    return false;
  }
}

// Web line budget of the configuration-AP clients (contract section 24, since 0.28.0): written and read by the httpd
// task only (on_open and host_verdict), reset at every new AP run.
ap_diag::Budget s_ap_diag;

// Takes one line of the AP client `ip` from the budget of AP run `run`; returns true when the caller logs its line.
// Logs the suppression line itself when the budget just ended.  httpd task.
bool ap_line_allowed(const std::uint8_t (&ip)[4], std::uint16_t run)
{
  s_ap_diag.sync_run(run);
  const ap_diag::Decision d = s_ap_diag.take(ip);
  if (d == ap_diag::Decision::Suppressed)
  {
    char line[ap_diag::kLineCap];
    if (ap_diag::format_suppressed(ip, line, sizeof line))
    {
      LOGI(kTag, "%s", line);
    }
  }
  return d == ap_diag::Decision::Log;
}

// Logs the connect (`refused` false) or refusal line of a new session on socket `fd` when it arrived on the
// configuration AP and its client has budget left; `clients` and `limit` are on_open's counts.  Nothing is built on a
// board without Wi-Fi.  noinline: the line buffer leaves the stack before httpd goes on.  httpd task.
[[gnu::noinline]] void log_ap_session([[maybe_unused]] int fd, [[maybe_unused]] unsigned clients,
                                      [[maybe_unused]] unsigned limit, [[maybe_unused]] bool refused)
{
  if constexpr (board::kFeatures.wifi)
  {
    const net::Status st = net::status();
    ap_diag::Peer client;
    if (!on_config_ap(fd, st) || !socket_ipv4(fd, true, client) || !ap_line_allowed(client.ip, st.ap_run))
    {
      return;
    }
    char line[ap_diag::kLineCap];
    if (refused)
    {
      if (ap_diag::format_refused(client, limit, line, sizeof line))
      {
        LOGW(kTag, "%s", line);
      }
    }
    else if (ap_diag::format_connected(client, fd, clients, limit, line, sizeof line))
    {
      LOGI(kTag, "%s", line);
    }
  }
}

// Logs the request line (method, path without the query, Host, verdict) of a request that arrived on the
// configuration AP (`on_ap`) when its client has budget left; never the query, body, cookies or other headers.  Nothing
// is built on a board without Wi-Fi.  noinline as log_ap_session.  httpd task.
[[gnu::noinline]] void log_ap_request([[maybe_unused]] httpd_req_t *req, [[maybe_unused]] const net::Status &st,
                                      [[maybe_unused]] bool on_ap, [[maybe_unused]] const char *host,
                                      [[maybe_unused]] captive::HostVerdict verdict)
{
  if constexpr (board::kFeatures.wifi)
  {
    ap_diag::Peer client;
    if (!on_ap || !socket_ipv4(httpd_req_to_sockfd(req), true, client) || !ap_line_allowed(client.ip, st.ap_run))
    {
      return;
    }
    const char *q = std::strchr(req->uri, '?');
    const size_t n = q != nullptr ? static_cast<size_t>(q - req->uri) : std::strlen(req->uri);
    char line[ap_diag::kLineCap];
    if (ap_diag::format_request(client.ip, http_method_str(static_cast<enum http_method>(req->method)), req->uri, n,
                                host, verdict, line, sizeof line))
    {
      LOGI(kTag, "%s", line);
    }
  }
}

} // namespace

// See http_server.h.  The own names: every link address, the AP address, the hostname (DHCP name), <hostname>.local
// and the vhost startupPortal gave the device at its last answered registration (captive::portal_vhost_ok).  The
// hostname comes from the net snapshot: a settings copy here would put the whole product settings on the httpd stack
// (2048 B frame on a product with 1.1 KB settings, op. 2026-11-04).  noinline: the snapshots leave the stack before the
// route's handler runs.  httpd task.
[[gnu::noinline]] captive::HostVerdict host_verdict(httpd_req_t *req)
{
  const net::Status st = net::status();
  char mdns[sizeof st.hostname + sizeof(".local")];
  snprintf(mdns, sizeof mdns, "%s.local", st.hostname);
  // The vhost exists only with the startupPortal registration (net::kStartupPortal).
  net::PortalStatus portal;
  bool vhost_own = false;
  if constexpr (net::kStartupPortal)
  {
    portal = net::portal_status();
    vhost_own = captive::portal_vhost_ok(portal.state == net::PortalState::Registered, portal.vhost, st.hostname);
  }
  const char *const own[] = {st.ip,     st.links[net::kLinkSta].ip, st.links[net::kLinkAp].ip,
                             st.links[net::kLinkEth].ip, st.ap_ip, st.hostname,
                             mdns,      vhost_own ? portal.vhost : nullptr};
  char host[kHostHeaderMax];
  const bool has_host = httpd_req_get_hdr_value_str(req, "Host", host, sizeof host) == ESP_OK;
  char path[kHostHeaderMax];
  const char *q = std::strchr(req->uri, '?');
  const size_t n = q != nullptr ? static_cast<size_t>(q - req->uri) : std::strlen(req->uri);
  snprintf(path, sizeof path, "%.*s", static_cast<int>(n < sizeof path ? n : sizeof path - 1), req->uri);
  const bool is_get = req->method == HTTP_GET;
  const bool on_ap = on_config_ap(httpd_req_to_sockfd(req), st);
  // A name the product allows besides its own (contract section 4.1, host_allowed_extra) is served like an own one.
  const captive::HostVerdict verdict = captive::allow_extra_host(
      captive::guard_host(path, has_host ? host : nullptr, own, sizeof(own) / sizeof(own[0]), is_get, is_get && on_ap),
      has_host ? host : nullptr, host_allowed_extra);
  log_ap_request(req, st, on_ap, has_host ? host : nullptr, verdict);
  if (verdict == captive::HostVerdict::Refuse && !s_host_refused_logged.exchange(true))
  {
    LOGW(kTag, "request with a foreign Host refused (%s)", has_host ? host : "none");
  }
  return verdict;
}

// See http_server.h.
bool arrived_on_config_ap(httpd_req_t *req)
{
  return on_config_ap(httpd_req_to_sockfd(req), net::status());
}

// See http_server.h.  httpd task.
bool host_guard(httpd_req_t *req, esp_err_t &result)
{
  const captive::HostVerdict verdict = host_verdict(req);
  if (verdict == captive::HostVerdict::Allow)
  {
    return true;
  }
  if (verdict == captive::HostVerdict::Redirect)
  {
    // Configuration portal: the AP's DNS answers every name, so a system's connectivity probe lands here; the
    // redirect makes the system open the setup page by itself.
    char ap_ip[sizeof(net::Status::ap_ip)];
    snprintf(ap_ip, sizeof ap_ip, "%s", net::status().ap_ip);
    char location[sizeof("http://") + sizeof ap_ip + 1];
    snprintf(location, sizeof location, "http://%s/", ap_ip);
    result = send_redirect(req, location);
    return false;
  }
  drop_unread_body(req);
  result = send_error(req, 403, "nieznana nazwa urządzenia w adresie");
  return false;
}

namespace
{

// Anti-framing headers of every page file (WB-3): no other site may show the page in a frame (clickjacking of the
// settings and the login).  Old browsers read X-Frame-Options, new ones the CSP.  With nosniff, Content-Encoding, ETag
// and Cache-Control a 200 carries 6 extra headers, a 304 four (httpd's default limit is 8).  Logged when httpd refuses
// them.  httpd task.
void set_frame_guard(httpd_req_t *req)
{
  if (httpd_resp_set_hdr(req, "X-Frame-Options", "DENY") != ESP_OK ||
      httpd_resp_set_hdr(req, "Content-Security-Policy", "frame-ancestors 'none'") != ESP_OK)
  {
    LOGW(kTag, "frame guard headers not set");
  }
}

// GET /* (registered last): a page file from web_assets with an ETag of the whole page set; 304 when the browser has
// it, and the browser lifetime of asset_cache.  A foreign Host never reaches it (host_guard in the route trampoline;
// on the AP it is redirected to the panel there).
esp_err_t handle_asset(httpd_req_t *req)
{

  // ścieżka bez parametrów zapytania
  char path[64];
  const char *q = std::strchr(req->uri, '?');
  const size_t n = q != nullptr ? static_cast<size_t>(q - req->uri) : std::strlen(req->uri);
  if (n >= sizeof(path))
  {
    return send_error(req, 404, "nie znaleziono");
  }
  std::memcpy(path, req->uri, n);
  path[n] = '\0';

  const Asset *asset = find_asset(path);
  if (asset == nullptr)
  {
    return send_error(req, 404, "nie znaleziono");
  }
  char etag[24];
  snprintf(etag, sizeof(etag), "\"%s\"", assets_hash());
  char inm[24];
  if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof(inm)) == ESP_OK && std::strcmp(inm, etag) == 0)
  {
    httpd_resp_set_status(req, status_line(304));
    set_frame_guard(req);
    set_nosniff(req);
    httpd_resp_set_hdr(req, "ETag", etag);
    return httpd_resp_send(req, nullptr, 0);
  }
  httpd_resp_set_type(req, asset->type);
  set_frame_guard(req);
  set_nosniff(req);
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "ETag", etag);
  // httpd keeps the pointer until the send below, which runs before this buffer ends.  The query is read without a
  // copy, so one of any length only misses the version and revalidates.
  char cache_control[asset_cache::kCacheControlBytes];
  asset_cache::cache_control(asset_cache::is_html_type(asset->type),
                             asset_cache::query_value(q != nullptr ? q + 1 : "", "v"), assets_hash(),
                             cfg::kAssetMaxAgeS, cache_control);
  httpd_resp_set_hdr(req, "Cache-Control", cache_control);
  return httpd_resp_send(req, reinterpret_cast<const char *>(asset->data), static_cast<ssize_t>(asset->len));
}

namespace
{

// HTTP status of an httpd error code (esp_http_server.h, IDF 5.5).
uint16_t httpd_status(httpd_err_code_t error)
{
  switch (error)
  {
  case HTTPD_501_METHOD_NOT_IMPLEMENTED: return 501;
  case HTTPD_505_VERSION_NOT_SUPPORTED: return 505;
  case HTTPD_400_BAD_REQUEST: return 400;
  case HTTPD_401_UNAUTHORIZED: return 401;
  case HTTPD_403_FORBIDDEN: return 403;
  case HTTPD_404_NOT_FOUND: return 404;
  case HTTPD_405_METHOD_NOT_ALLOWED: return 405;
  case HTTPD_408_REQ_TIMEOUT: return 408;
  case HTTPD_411_LENGTH_REQUIRED: return 411;
  case HTTPD_414_URI_TOO_LONG: return 414;
  case HTTPD_431_REQ_HDR_FIELDS_TOO_LARGE: return 431;
  default: return 500;
  }
}

// Warns once per status per boot: "httpd error <status> on <method> <path>" (path without the query, cut at
// ap_diag::kPathMax).  httpd task only (the guard is not locked).
void log_httpd_error(httpd_req_t *req, uint16_t status)
{
  static http_error::OncePerCode s_logged;
  if (!s_logged.first(status))
  {
    return;
  }
  char path[ap_diag::kPathMax + 1] = {};
  const char *uri = req->uri;
  size_t n = 0;
  while (uri[n] != '\0' && uri[n] != '?' && n < ap_diag::kPathMax)
  {
    path[n] = uri[n];
    ++n;
  }
  const char *method = http_method_str(static_cast<http_method>(req->method));
  LOGW(kTag, "httpd error %u on %s %s", static_cast<unsigned>(status), method, path);
}

} // namespace

// The server's own error replies (404 of an unknown route, 408 receive timeout, 431 headers too large, 500, the other
// httpd_err_code_t values): an `/api/` request gets the JSON error reply with a Polish text (since 0.32.0, the page
// shows it instead of a bare "HTTP <n>"), every other one the default reply with X-Frame-Options: DENY and nosniff
// added, as on every other reply (op. 2026-11-06, audit W-12).  ESP_FAIL closes the session like the default handling
// does.  httpd task.
esp_err_t on_httpd_error(httpd_req_t *req, httpd_err_code_t error)
{
  const uint16_t status = httpd_status(error);
  log_httpd_error(req, status);
  // a status without a status line (501, 505) keeps the default reply
  if (std::strncmp(req->uri, "/api/", 5) == 0 && http_status::line(status) != nullptr)
  {
    const char *text = http_error::text(status);
    char fallback[40];
    if (text == nullptr)
    {
      std::snprintf(fallback, sizeof fallback, "błąd urządzenia (HTTP %u)", static_cast<unsigned>(status));
      text = fallback;
    }
    send_error(req, status, text);
    return ESP_FAIL;
  }
  set_security_headers(req);
  httpd_resp_send_err(req, error, nullptr);
  return ESP_FAIL;
}

// Session open hook (httpd task): counts the client socket and notes its activity.  While the open sessions, counted
// with it and without the ones already being closed for earlier new sessions, exceed the client limit (the TFTP window
// borrows one web socket, core/sockets.h), the least recently used idle other session is closed for it (Z-584); only
// when every other session is busy is the new one refused.  A refused session is closed by httpd through on_close(),
// which takes the count back.  Every reply of the session goes through the bounded send (Z-232).  A session of a
// configuration-AP client gets its connect or refusal line (log_ap_session).
esp_err_t on_open(httpd_handle_t hd, int sockfd)
{
  sockets::opened(sockets::Service::Http);
  reply_send_install(hd, sockfd);
  socket_budget::HttpSession *slot = session_of(-1);
  if (slot != nullptr)
  {
    *slot = socket_budget::HttpSession{sockfd, now_ms(), false};
    publish_session(session_index(slot));
  }
  if constexpr (kWsPush.enabled)
  {
    if (slot != nullptr)
    {
      set_websocket(session_index(slot), false);
    }
    raise_websockets();
  }
  const std::uint8_t limit = sockets::http_client_limit();
  const std::uint8_t closing = s_lru_closing.load();
  const std::uint8_t open = sockets::http_clients();
  const std::uint8_t counted = open > closing ? static_cast<std::uint8_t>(open - closing) : 0;
  if (!socket_budget::http_session_allowed(counted, limit) && !make_room_for(sockfd))
  {
    LOGD(kTag, "client fd %d refused, limit %u", sockfd, static_cast<unsigned>(limit));
    log_ap_session(sockfd, counted, limit, true);
    return ESP_FAIL;
  }
  log_ap_session(sockfd, counted, limit, false);
  return ESP_OK;
}

// Session close hook (httpd task): closes the socket (httpd leaves that to the hook), takes back its count, forgets
// its activity and, when it was an LRU close of on_open, that pending close.
void on_close(httpd_handle_t, int sockfd)
{
  reply_send_forget(sockfd);
  socket_budget::HttpSession *slot = session_of(sockfd);
  if (slot != nullptr)
  {
    // Freed for the app loop before the fd number can be reused (shut_overdue_sessions).
    s_session_watch[session_index(slot)].fd.store(-1);
  }
  close(sockfd);
  sockets::closed(sockets::Service::Http);
  if constexpr (kWsPush.enabled)
  {
    if (slot != nullptr)
    {
      set_websocket(session_index(slot), false);
    }
    ws_push_forget(sockfd);
  }
  if (slot != nullptr)
  {
    *slot = socket_budget::HttpSession{};
    publish_session(session_index(slot));
  }
  for (LruClose &pending : s_lru_fds)
  {
    if (pending.fd == sockfd)
    {
      pending.fd = -1;
      s_lru_closing.fetch_sub(1);
      break;
    }
  }
}

} // namespace

// Registers the page files under the wildcard "/*" - after every API route, which it would shadow.
void register_assets(httpd_handle_t server)
{
  static const httpd_uri_t assets = {"/*", HTTP_GET, handle_asset, nullptr};
  register_route(server, assets);
}

// Starts the server on the httpd task (core, priority and stack from cfg) and registers the routes.
// Called once after the TCP/IP stack is up; false = server not started (reported to supervisor).
bool start()
{
  if (s_server != nullptr)
  {
    return true;
  }
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = cfg::kHttpPort;
  config.stack_size = cfg::kHttpdStackBytes;
  config.task_priority = cfg::kHttpdPriority;
  config.core_id = cfg::kHttpdCore;
  config.max_uri_handlers = cfg::kHttpMaxUriHandlers;
  config.max_open_sockets = cfg::kHttpMaxOpenSockets;
  config.recv_wait_timeout = cfg::kHttpRecvTimeoutS;
  config.send_wait_timeout = cfg::kHttpSendTimeoutS;
  config.lru_purge_enable = true; // brak wolnych gniazd -> zamknięcie najdłużej nieużywanego
  config.uri_match_fn = httpd_uri_match_wildcard;
  config.open_fn = on_open;
  config.close_fn = on_close;
  // Stack in PSRAM only when the board's stack table says so (cfg::kHttpdStackInPsram, false on every board: the
  // handlers map flash); when the server cannot start that way it is started once more with an internal stack.
  if constexpr (cfg::kHttpdStackInPsram)
  {
    config.task_caps = psram::kCaps;
  }
  // Listener and control socket; the client sockets are counted by on_open/on_close.
  sockets::set_used(sockets::Service::Http, cfg::kHttpFixedSockets);
  esp_err_t err = httpd_start(&s_server, &config);
  if (err != ESP_OK && cfg::kHttpdStackInPsram)
  {
    LOGW(kTag, "server start with the PSRAM stack failed: %s, using internal RAM", esp_err_to_name(err));
    s_server = nullptr;
    config.task_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    err = httpd_start(&s_server, &config);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "server start failed: %s", esp_err_to_name(err));
    s_server = nullptr;
    sockets::set_used(sockets::Service::Http, 0);
    sockets::failed(sockets::Service::Http);
    supervisor::note_http_server_started(false);
    return false;
  }
  for (int code = 0; code < HTTPD_ERR_CODE_MAX; ++code)
  {
    const esp_err_t herr = httpd_register_err_handler(s_server, static_cast<httpd_err_code_t>(code), on_httpd_error);
    if (herr != ESP_OK)
    {
      LOGW(kTag, "error handler %d not registered: %s", code, esp_err_to_name(herr));
    }
  }
  const std::uint8_t before = registered_routes();
  const std::uint8_t skipped_before = skipped_routes();
  register_all_routes(s_server);
  // Once per start: the constexpr table (routes.h) drifted from the code, or a registration was refused.
  // Routes left out by the web mode of the crash escalation count as accounted for.
  const std::uint8_t registered = static_cast<std::uint8_t>(registered_routes() - before);
  const std::uint8_t skipped = static_cast<std::uint8_t>(skipped_routes() - skipped_before);
  if (registered + skipped != kRouteCount)
  {
    LOGE(kTag, "routes registered %u, left out %u, expected %u (web::kRouteCount)", static_cast<unsigned>(registered),
         static_cast<unsigned>(skipped), static_cast<unsigned>(kRouteCount));
  }
  if (skipped != 0)
  {
    LOGW(kTag, "crash escalation: web mode %s, %u routes left out",
         crash_escalation::web_mode_name(supervisor::web_mode()), static_cast<unsigned>(skipped));
  }
  supervisor::note_http_server_started(true);
  LOGI(kTag, "server started on port %u", cfg::kHttpPort);
  return true;
}

// httpd_queue_work on the running server; the result logged with esp_err_to_name.
bool queue_httpd_work(void (*fn)(void *arg), void *arg)
{
  if (s_server == nullptr)
  {
    return false;
  }
  const esp_err_t err = httpd_queue_work(s_server, fn, arg);
  if (err != ESP_OK)
  {
    LOGW(kTag, "httpd work not queued: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

namespace
{

// The first `excess` of the `n` client sockets `fds` that are no WebSocket session of the status push, moved to the
// front of `fds`; returns how many.  The limit leaves room for the WebSocket sessions (ws_push::cap_fits()).  App loop.
std::size_t without_websockets(int *fds, std::size_t n, std::uint8_t excess)
{
  int websocket_fds[cfg::kHttpMaxOpenSockets];
  std::size_t ws_n = 0;
  for (std::size_t i = 0; i < cfg::kHttpMaxOpenSockets; ++i)
  {
    if (s_watch_websocket[i].load())
    {
      websocket_fds[ws_n++] = s_session_watch[i].fd.load();
    }
  }
  int picked[cfg::kHttpMaxOpenSockets];
  const std::size_t kept = socket_budget::sessions_to_trim(fds, n, websocket_fds, ws_n, excess, picked);
  std::memcpy(fds, picked, kept * sizeof(int));
  return kept;
}

} // namespace

// Closes the client sessions above the current limit (the excess of the open list, in list order) through
// httpd_sess_trigger_close, which runs the close in the httpd task.  Application loop, every pass; does nothing while
// the clients fit or while an earlier request is younger than cfg::kHttpTrimRetryMs.
void apply_client_limit()
{
  if (s_server == nullptr)
  {
    return;
  }
  shut_overdue_sessions();
  // Sessions on_open already closes for new ones (Z-584) are not counted again.
  const std::uint8_t open = sockets::http_clients();
  const std::uint8_t closing = s_lru_closing.load();
  std::uint8_t excess = socket_budget::http_sessions_to_close(
      open > closing ? static_cast<std::uint8_t>(open - closing) : 0, sockets::http_client_limit());
  const std::uint32_t now = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
  if (excess == 0 || (s_trim_sent && now - s_trim_at < cfg::kHttpTrimRetryMs))
  {
    s_trim_sent = s_trim_sent && excess != 0;
    return;
  }
  s_trim_sent = true;
  s_trim_at = now;
  int fds[cfg::kHttpMaxOpenSockets];
  size_t n = cfg::kHttpMaxOpenSockets;
  const esp_err_t err = httpd_get_client_list(s_server, &n, fds);
  if (err != ESP_OK)
  {
    LOGW(kTag, "client list: %s", esp_err_to_name(err));
    return;
  }
  if constexpr (kWsPush.enabled)
  {
    n = without_websockets(fds, n, excess);
  }
  for (size_t i = 0; i < n && excess > 0; ++i, --excess)
  {
    const esp_err_t c = httpd_sess_trigger_close(s_server, fds[i]);
    if (c != ESP_OK)
    {
      LOGW(kTag, "close of client fd %d: %s", fds[i], esp_err_to_name(c));
    }
    else
    {
      LOGI(kTag, "client fd %d closed for the TFTP window", fds[i]);
    }
  }
}

// See http_server.h.  The probe goes through the server's control socket (local, no TCP open, no network): it proves
// the server task runs its loop, and a LAN outage cannot fail it.
void liveness_step()
{
  if (s_server == nullptr || !supervisor::ota_pending_verify())
  {
    return;
  }
  const std::uint32_t now = now_ms();
  if (s_probe_sent && now - s_probe_at < cfg::kOtaWebProbeMs)
  {
    return;
  }
  s_probe_sent = true;
  s_probe_at = now;
  const esp_err_t err = httpd_queue_work(s_server, [](void *) { supervisor::note_http_alive(); }, nullptr);
  if (err != ESP_OK)
  {
    LOGW(kTag, "liveness probe: %s", esp_err_to_name(err));
  }
}

// Request start / end of the session on `fd` (route trampoline of register_route, httpd task): busy while its handler
// runs, the end time is its last activity.
void note_session_request(int fd, bool begin)
{
  socket_budget::HttpSession *slot = session_of(fd);
  if (slot == nullptr)
  {
    return;
  }
  slot->busy = begin;
  slot->last_ms = now_ms();
  publish_session(session_index(slot));
  if constexpr (kWsPush.enabled)
  {
    if (!begin)
    {
      raise_websockets();
    }
  }
}

// See http_server.h.
void note_session_websocket(int fd)
{
  socket_budget::HttpSession *slot = session_of(fd);
  if (slot != nullptr)
  {
    set_websocket(session_index(slot), true);
  }
}

// See http_server.h.
bool close_session(int fd)
{
  if (s_server == nullptr)
  {
    return false;
  }
  const esp_err_t err = httpd_sess_trigger_close(s_server, fd);
  if (err != ESP_OK)
  {
    LOGW(kTag, "close of client fd %d: %s", fd, esp_err_to_name(err));
    return false;
  }
  return true;
}

// true while the server runs.
bool running()
{
  return s_server != nullptr;
}

} // namespace web
