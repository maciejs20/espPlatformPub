// Shared administrator login (web/auth.h, web-auth.md, docs/contract.md section 4.1): the routes of /api/auth, setup,
// login, logout and password, the access checks of every route and the setup gate.  Logic is in lib/web/web_session;
// here are the mbedTLS primitives, the product's hash store and HTTP.  Sessions live in RAM and end at restart; the
// cookie is `panelSession`.  httpd task (auth_counters() and hash_stored_password() any task).

#include "web/auth.h"

#include <esp_random.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include <array>
#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "core/log.h"
#include "core/supervisor.h"
#include "web/http_util.h"
#include "web/routes.h"
#include "web/wifi_setup.h"

namespace web
{

namespace
{

constexpr const char *kTag = "auth";
constexpr std::size_t kHeaderBytes = 128;
// Cookie header with other cookies of the host beside ours.
constexpr std::size_t kCookieHeaderBytes = 256;

// Counters of auth_counters(): plain statics, so in SRAM (atomics on PSRAM are not allowed); written by httpd, read by
// any task, relaxed (independent totals).
std::atomic<uint32_t> s_refused{0};
std::atomic<uint32_t> s_failed{0};
std::atomic<uint32_t> s_locked{0};

// PBKDF2-HMAC-SHA256 of mbedTLS.
bool pbkdf2(std::string_view password, const uint8_t *salt, size_t salt_length, uint32_t iterations, uint8_t *out,
            size_t out_length)
{
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, reinterpret_cast<const unsigned char *>(password.data()),
                                       password.size(), salt, salt_length, iterations, out_length, out) == 0;
}

// HMAC-SHA256 of mbedTLS.
bool hmac(const uint8_t *key, size_t key_length, const uint8_t *data, size_t length, uint8_t *out)
{
  return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, key_length, data, length, out) == 0;
}

// Fills `out` from the hardware random source.
void random_bytes(uint8_t *out, size_t length)
{
  esp_fill_random(out, length);
}

// Failed logins per source address (5 failures lock that source for 5 minutes, web_session::kLockoutMs).
web_session::LoginGuard s_guard;

// Log throttles, one per refusal kind (web_session::kRefusalLogRepeatMs).
web_session::RefusalLog s_log_forbidden;
web_session::RefusalLog s_log_setup;
web_session::RefusalLog s_log_login;

// IPv4 of the peer of `req` in network order (also an IPv4-mapped IPv6 peer); 0 when unknown, which the login guard
// counts as one source.
uint32_t peer_ipv4(httpd_req_t *req)
{
  sockaddr_storage addr{};
  socklen_t len = sizeof addr;
  if (getpeername(httpd_req_to_sockfd(req), reinterpret_cast<sockaddr *>(&addr), &len) != 0)
  {
    return 0;
  }
  if (addr.ss_family == AF_INET)
  {
    return reinterpret_cast<const sockaddr_in *>(&addr)->sin_addr.s_addr;
  }
#if LWIP_IPV6
  if (addr.ss_family == AF_INET6)
  {
    const sockaddr_in6 *a6 = reinterpret_cast<const sockaddr_in6 *>(&addr);
    if (a6->sin6_addr.un.u32_addr[0] == 0 && a6->sin6_addr.un.u32_addr[1] == 0 &&
        a6->sin6_addr.un.u32_addr[2] == PP_HTONL(0x0000FFFFUL))
    {
      return a6->sin6_addr.un.u32_addr[3];
    }
  }
#endif
  return 0;
}

// Created on first use: the constructor draws the signing key.
web_session::Sessions &sessions()
{
  static web_session::Sessions instance(hmac, random_bytes);
  return instance;
}

// Milliseconds since boot.
uint64_t now_ms()
{
  return static_cast<uint64_t>(esp_timer_get_time()) / 1000;
}

// The stored hash over the product's backend, created at the first request (auth_backend() and
// auth_unreadable_opens_setup() called once).
web_session::HashStore &hash_store()
{
  static web_session::HashStore instance(auth_backend(), auth_unreadable_opens_setup()
                                                             ? web_session::UnreadablePolicy::OpensSetup
                                                             : web_session::UnreadablePolicy::FailClosed);
  return instance;
}

// The stored hash, read until a read succeeds. Only a missing value means no password; any other error or a blob of
// another size leaves the state Unknown, so setup, login and guarded routes answer 503 and the next request reads
// again (Z-593). With the product hook auth_unreadable_opens_setup() true such a value counts as none and setup
// opens instead. One error line per boot either way.
web_session::PasswordState password_state()
{
  static bool s_logged = false;
  std::size_t size = 0;
  const web_session::PasswordState state = hash_store().state(&size);
  if (state == web_session::PasswordState::Unknown && !s_logged)
  {
    s_logged = true;
    LOGE(kTag, "stored password unreadable, size %u", static_cast<unsigned>(size));
  }
  if (hash_store().unreadable() && !s_logged)
  {
    s_logged = true;
    LOGE(kTag, "admin password unreadable - setup opens");
  }
  return state;
}

// Whether an administrator password counts as set: below the minimum iterations it counts as none.
bool password_set()
{
  return password_state() == web_session::PasswordState::Set;
}

// Header `name` of `req` into `out`; empty when absent or too long. False only when it was longer than `cap`.
bool header_text(httpd_req_t *req, const char *name, char *out, size_t cap)
{
  const esp_err_t err = httpd_req_get_hdr_value_str(req, name, out, cap);
  if (err != ESP_OK)
  {
    out[0] = '\0';
  }
  return err != ESP_ERR_HTTPD_RESULT_TRUNC;
}

// The value of our cookie in the request; empty when absent.
std::string_view read_cookie(httpd_req_t *req, char (&buffer)[kCookieHeaderBytes])
{
  header_text(req, "Cookie", buffer, sizeof buffer);
  return web_session::session_token(buffer);
}

// Whether the request names a live session.
bool session_valid(httpd_req_t *req)
{
  char buffer[kCookieHeaderBytes];
  const std::string_view cookie = read_cookie(req, buffer);
  return !cookie.empty() && sessions().valid(cookie, now_ms());
}

// The CSRF check of web_session on this request's headers. The Host check of the former product code is gone: the
// route trampoline's host_guard refuses a foreign Host (DNS rebinding) before any handler runs.
bool csrf_passed(httpd_req_t *req)
{
  char requested_with[16];
  char origin[kHeaderBytes];
  char site[16];
  char host[64];
  // A header cut short fails closed (Z-593).
  bool whole = header_text(req, "X-Requested-With", requested_with, sizeof requested_with);
  whole = header_text(req, "Origin", origin, sizeof origin) && whole;
  whole = header_text(req, "Sec-Fetch-Site", site, sizeof site) && whole;
  whole = header_text(req, "Host", host, sizeof host) && whole;
  return web_session::csrf_ok({requested_with, origin, site, host, !whole});
}

// Logs a refusal of one kind through its throttle: line "<kind> <uri> (n)".
void log_refusal(web_session::RefusalLog &log, const char *kind, httpd_req_t *req)
{
  const uint32_t n = log.refused(static_cast<uint32_t>(now_ms()), web_session::kRefusalLogRepeatMs);
  if (n != 0)
  {
    LOGW(kTag, "%s %s (%u)", kind, req->uri, static_cast<unsigned>(n));
  }
}

// An admitted request: the next refusal of every kind is logged at once.
void log_admitted()
{
  s_log_forbidden.admitted();
  s_log_setup.admitted();
  s_log_login.admitted();
}

// Sends a refusal for a decision other than Allow, counts and logs it; the body may be unread. Returns the send result.
esp_err_t refuse(httpd_req_t *req, web_session::Decision decision)
{
  drop_unread_body(req);
  s_refused.fetch_add(1, std::memory_order_relaxed);
  switch (decision)
  {
    case web_session::Decision::AlreadySet:
      return send_error(req, 409, "hasło jest już ustawione");
    case web_session::Decision::Forbidden:
      log_refusal(s_log_forbidden, "forbidden", req);
      return send_error(req, 403, "zapytanie z innej strony odrzucone");
    case web_session::Decision::SetupRequired:
      log_refusal(s_log_setup, "setup required", req);
      return send_error(req, 401, "najpierw ustaw hasło administratora");
    case web_session::Decision::Unavailable:
      return send_error(req, 503, "zapisane hasło jest nieczytelne, spróbuj ponownie");
    default:
      log_refusal(s_log_login, "login required", req);
      return send_error(req, 401, "wymagane logowanie");
  }
}

// Sends the Set-Cookie header of `cookie` (empty clears it); the server reads the text when the reply goes out, so it
// stays static. The buffer holds the longest token, so the text always fits.
void set_cookie(httpd_req_t *req, const char *cookie)
{
  static std::array<char, web_session::kSetCookieBytes> header;
  web_session::set_cookie_text(cookie, header.data(), header.size());
  httpd_resp_set_hdr(req, "Set-Cookie", header.data());
}

// Starts a session and sets its cookie on this reply; false when the session could not be created.
bool start_session(httpd_req_t *req)
{
  char cookie[web_session::kCookieBytes];
  if (!sessions().create(now_ms(), cookie, sizeof cookie))
  {
    return false;
  }
  set_cookie(req, cookie);
  return true;
}

// Answers {"ok":true,"message"}.
esp_err_t send_ok(httpd_req_t *req, const char *message)
{
  JsonDocument doc;
  doc["ok"] = true;
  doc["message"] = message;
  return send_json(req, 200, doc);
}

// Starts a session and answers {"ok":true,"message"} with its cookie.
esp_err_t answer_with_session(httpd_req_t *req, const char *message)
{
  if (!start_session(req))
  {
    return send_error(req, 500, "nie udało się utworzyć sesji");
  }
  return send_ok(req, message);
}

// Polish text of a refused password; the rule of web-auth.md.
const char *password_text(web_session::PasswordProblem problem)
{
  switch (problem)
  {
    case web_session::PasswordProblem::TooShort:
      return "hasło musi mieć co najmniej 8 znaków";
    case web_session::PasswordProblem::TooLong:
      return "hasło jest za długie";
    case web_session::PasswordProblem::NoDigit:
      return "hasło musi zawierać cyfrę";
    default:
      return "hasło musi zawierać znak specjalny";
  }
}

// The time a password request spent in the hash (PBKDF2, with the store) and in the product hook auth_password_known.
struct PasswordTiming
{
  uint32_t hash_ms = 0;
  uint32_t product_ms = 0;
};

// Milliseconds since `start_ms` (now_ms), for the timing line.
uint32_t elapsed_ms(uint64_t start_ms)
{
  return static_cast<uint32_t>(now_ms() - start_ms);
}

// One info line per successful setup, login or password change with its timing (evidence for the wait after the
// setup, op. 2026-11-20); `kind` is "setup", "login" or "change".  Never the password.  httpd task.
void log_password_timing(const char *kind, const PasswordTiming &t)
{
  LOGI(kTag, "password %s (hash %" PRIu32 " ms, product %" PRIu32 " ms)", kind, t.hash_ms, t.product_ms);
}

// Hashes and stores a new password and hands it to the product (auth_password_known), adding the times to `timing`;
// on failure the answer is sent and false returned.
bool store_new_password(httpd_req_t *req, std::string_view password, PasswordTiming &timing)
{
  const web_session::PasswordProblem problem = web_session::password_problem(password);
  if (problem != web_session::PasswordProblem::None)
  {
    send_error(req, 400, password_text(problem), "password");
    return false;
  }
  supervisor::WdtRequestGuard wdt("http_auth");
  wdt.feed(); // the body has arrived: the wait for it must not count against the hash (Z-244)
  web_session::StoredHash hash;
  uint64_t start = now_ms();
  if (!web_session::hash_password(password, pbkdf2, random_bytes, hash) || !hash_store().save(hash))
  {
    LOGE(kTag, "password not stored");
    send_error(req, 500, "nie udało się zapisać hasła");
    return false;
  }
  timing.hash_ms += elapsed_ms(start);
  start = now_ms();
  auth_password_known(password);
  timing.product_ms = elapsed_ms(start);
  return true;
}

// GET /api/auth, open: the access state and the product's extra fields (auth_extra).
esp_err_t handle_auth(httpd_req_t *req)
{
  JsonDocument doc;
  const bool set = password_set();
  doc["passwordSet"] = set;
  doc["loggedIn"] = set && session_valid(req);
  wifi_setup_auth_field(req, doc); // apSetup, only with the wizard routes (section 26)
  auth_extra(doc);
  return send_json(req, 200, doc);
}

// POST /api/setup {"password"}: only while no password is set; logs in on success.
esp_err_t handle_setup(httpd_req_t *req)
{
  const web_session::Decision decision =
      web_session::decide(web_session::Access::Setup, true, password_state(), false, csrf_passed(req));
  if (decision != web_session::Decision::Allow)
  {
    return refuse(req, decision);
  }
  JsonDocument doc;
  PasswordTiming timing;
  if (!read_json(req, doc) || !store_new_password(req, doc["password"] | "", timing))
  {
    return ESP_OK;
  }
  log_password_timing("setup", timing);
  return answer_with_session(req, web_session::kSetupDoneText);
}

// The password check of a login after the body arrived; answers and notes the result for `source`.
esp_err_t check_login(httpd_req_t *req, std::string_view password, uint32_t source)
{
  supervisor::WdtRequestGuard wdt("http_auth");
  wdt.feed(); // the body has arrived: the wait for it must not count against the hash (Z-244)
  PasswordTiming timing;
  uint64_t start = now_ms();
  const web_session::Verify verdict = web_session::verify_password(password, hash_store().stored(), pbkdf2);
  timing.hash_ms = elapsed_ms(start);
  switch (verdict)
  {
    case web_session::Verify::Ok:
      s_guard.succeeded(source);
      start = now_ms();
      auth_password_known(password);
      timing.product_ms = elapsed_ms(start);
      log_password_timing("login", timing);
      return answer_with_session(req, web_session::kLoginDoneText);
    case web_session::Verify::Wrong:
      s_failed.fetch_add(1, std::memory_order_relaxed);
      if (s_guard.failed(source, now_ms()))
      {
        LOGW(kTag, "login locked for one source after %u failures",
             static_cast<unsigned>(web_session::kMaxFailedLogins));
      }
      return send_error(req, 401, "błędne hasło", "password");
    default:
      return send_error(req, 503, "sprawdzenie hasła jest niedostępne");
  }
}

// POST /api/login {"password"}: lockout after failures per source, one log line per lockout.
esp_err_t handle_login(httpd_req_t *req)
{
  if (!csrf_passed(req))
  {
    return refuse(req, web_session::Decision::Forbidden);
  }
  const web_session::PasswordState state = password_state();
  if (state != web_session::PasswordState::Set)
  {
    return refuse(req, state == web_session::PasswordState::Unknown ? web_session::Decision::Unavailable
                                                                    : web_session::Decision::SetupRequired);
  }
  const uint32_t source = peer_ipv4(req);
  const uint32_t locked_s = s_guard.locked_for_s(source, now_ms());
  if (locked_s > 0)
  {
    drop_unread_body(req);
    s_refused.fetch_add(1, std::memory_order_relaxed);
    s_locked.fetch_add(1, std::memory_order_relaxed);
    // Retry-After (seconds, RFC 9110 10.2.3): the page names the time left of the lockout; the buffer lives until
    // send_error() has sent the headers.
    char retry_after[12];
    snprintf(retry_after, sizeof(retry_after), "%" PRIu32, locked_s);
    httpd_resp_set_hdr(req, "Retry-After", retry_after);
    return send_error(req, 429, "za dużo prób, spróbuj za kilka minut");
  }
  JsonDocument doc;
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  return check_login(req, doc["password"] | "", source);
}

// POST /api/logout: ends the session on the server.
esp_err_t handle_logout(httpd_req_t *req)
{
  if (!csrf_passed(req))
  {
    return refuse(req, web_session::Decision::Forbidden);
  }
  char buffer[kCookieHeaderBytes];
  sessions().end(read_cookie(req, buffer));
  set_cookie(req, "");
  return send_ok(req, web_session::kLoggedOutText);
}

// POST /api/password {"current","password"}: session required; ends every session and starts a new one. A wrong
// current password is a form error, 400: a 401 would read as a lost session on the page.
esp_err_t handle_password(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument doc;
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  PasswordTiming timing;
  {
    supervisor::WdtRequestGuard wdt("http_auth");
    wdt.feed(); // the body has arrived: the wait for it must not count against the hash (Z-244)
    const uint64_t start = now_ms();
    if (web_session::verify_password(doc["current"] | "", hash_store().stored(), pbkdf2) != web_session::Verify::Ok)
    {
      s_failed.fetch_add(1, std::memory_order_relaxed);
      return send_error(req, 400, "błędne obecne hasło", "current");
    }
    timing.hash_ms = elapsed_ms(start);
  }
  if (!store_new_password(req, doc["password"] | "", timing))
  {
    return ESP_OK;
  }
  sessions().end_all();
  log_password_timing("change", timing);
  return answer_with_session(req, web_session::kPasswordChangedText);
}

// The access decision of web_session for a route of `access`; sends the refusal. true = go on.
bool require_access(httpd_req_t *req, web_session::Access access, bool state_changing)
{
  const bool session = access == web_session::Access::Session && session_valid(req);
  const bool csrf = !state_changing || csrf_passed(req);
  const web_session::Decision decision = web_session::decide(access, state_changing, password_state(), session, csrf);
  if (decision == web_session::Decision::Allow)
  {
    log_admitted();
    return true;
  }
  refuse(req, decision);
  return false;
}

} // namespace

// See web/auth.h.
void register_auth(httpd_handle_t server)
{
  static const httpd_uri_t kRoutes[] = {
      {"/api/auth", HTTP_GET, handle_auth, nullptr},          {"/api/setup", HTTP_POST, handle_setup, nullptr},
      {"/api/login", HTTP_POST, handle_login, nullptr},       {"/api/logout", HTTP_POST, handle_logout, nullptr},
      {"/api/password", HTTP_POST, handle_password, nullptr},
  };
  for (const httpd_uri_t &route : kRoutes)
  {
    register_route(server, route);
  }
}

// See web/http_util.h: a change that needs a session.
bool require_auth(httpd_req_t *req)
{
  return require_access(req, web_session::Access::Session, true);
}

// See web/auth.h.
bool require_everyday(httpd_req_t *req)
{
  return require_access(req, web_session::Access::Everyday, true);
}

// See web/auth.h: the Session row of the matrix as a read (no CSRF).
bool require_session_read(httpd_req_t *req)
{
  return require_access(req, web_session::Access::Session, false);
}

// See web/auth.h.
bool has_session(httpd_req_t *req)
{
  return session_valid(req);
}

// See web/http_util.h: shared reads only once a password is set. Reads no body and sends nothing.
bool allow_read(httpd_req_t *req)
{
  (void)req;
  return web_session::read_allowed(password_state());
}

// See web/http_util.h: the CSRF check alone, 403 for another page (kept for compatibility; use require_everyday).
bool require_same_origin(httpd_req_t *req)
{
  if (csrf_passed(req))
  {
    return true;
  }
  refuse(req, web_session::Decision::Forbidden);
  return false;
}

// See web/auth.h.
bool setup_gate(httpd_req_t *req, esp_err_t &result)
{
  const char *const uri = req->uri;
  if (web_session::route_access(uri, req->method == HTTP_GET) != web_session::Access::OpenRead)
  {
    return true;
  }
  const web_session::Decision decision =
      web_session::decide(web_session::Access::OpenRead, false, password_state(), false, true);
  if (decision == web_session::Decision::Allow)
  {
    return true;
  }
  result = refuse(req, decision);
  return false;
}

// See web/auth.h.
bool hash_stored_password(std::string_view password, web_session::StoredHash &out)
{
  return web_session::hash_any(password, pbkdf2, random_bytes, out);
}

// See web/auth.h.
bool replace_password_hash(httpd_req_t *req, const web_session::StoredHash &hash)
{
  if (!hash_store().save(hash))
  {
    LOGE(kTag, "restored password not stored");
    return false;
  }
  sessions().end_all();
  LOGI(kTag, "administrator password restored");
  if (!start_session(req))
  {
    LOGW(kTag, "no session after the restore");
  }
  return true;
}

// See web/auth.h.
AuthCounters auth_counters()
{
  return {s_refused.load(std::memory_order_relaxed), s_failed.load(std::memory_order_relaxed),
          s_locked.load(std::memory_order_relaxed)};
}

} // namespace web
