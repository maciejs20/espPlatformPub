#pragma once

// Shared helpers of the HTTP handlers (esp_http_server). Called only from httpd handlers.
//
// Handler rules:
//  - JSON responses only via send_json()/send_error() (one error format:
//    {"error": "...", "field": "..."}), web::JsonReply (a long reply in sections, Z-743) or, for the /api/status
//    reply cache, send_json_text(); redirects via send_redirect(),
//  - a state change (POST/PUT/DELETE) calls require_auth() (or require_everyday(), web/auth.h) first (POST
//    /api/config after parsing its body); it also refuses requests made by another page in the browser (CSRF),
//  - the body only via read_body()/read_json()/read_json_stream() (size limit, a stalled body ends before the
//    request watchdog).

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

namespace web
{

// X-Content-Type-Options: nosniff on the reply being built: the browser takes the content type as sent.  Set on every
// reply of the shared code; a product's own raw reply calls it too.  httpd task.
void set_nosniff(httpd_req_t *req);
// X-Frame-Options: DENY and X-Content-Type-Options: nosniff (in this order) on the reply being built: the two security
// headers every reply carries (web-auth rule).  Shared JSON and redirect replies set them; a product's own raw reply
// calls it.  httpd task.
void set_security_headers(httpd_req_t *req);
// Status line and the headers of every JSON reply: JSON type, X-Frame-Options: DENY, nosniff and the cache choice:
// `etag` nullptr (default) = "Cache-Control: no-store"; an entity tag (etag_match::valid(), e.g. "\"3f2a\"") =
// "Cache-Control: no-cache" and "ETag: <etag>", so the browser keeps the reply and asks with If-None-Match (contract
// section 15).  httpd keeps the `etag` pointer until the reply is sent: it must outlive that send.  httpd task.
void set_json_headers(httpd_req_t *req, int status, const char *etag = nullptr);
// Sends a JSON document with `status` (200, 400, ...). Caching disabled (or revalidated with `etag`, see
// set_json_headers()), X-Frame-Options: DENY, nosniff.  Streamed
// through the chunk buffer of web/json_reply (Z-743): one plain response when the text fits in one chunk, a chunked one
// otherwise; the text is never copied whole.  A document that ran out of memory while it was built
// (JsonDocument::overflowed(), fields silently missing) is not sent: 500 with a Polish error instead, counted in
// json_overflow_count().  A long reply is built in sections with web::JsonReply instead.
esp_err_t send_json(httpd_req_t *req, int status, const JsonDocument &doc, const char *etag = nullptr);
// Sends `len` bytes of serialised JSON `text` with `status` and the headers of send_json() (the /api/status reply
// cache, Z-726); `etag` as in set_json_headers().
esp_err_t send_json_text(httpd_req_t *req, int status, const char *text, std::size_t len,
                         const char *etag = nullptr);
// true = the request's If-None-Match matches `etag` (etag_match::if_none_match(), weak comparison, "*"): the browser
// holds the current reply, answer send_not_modified().  A missing header, one of etag_match::kHeaderBytes or more
// (read into a buffer of that size on the stack) or a malformed one is false: the full reply goes out.  httpd task.
bool etag_matches(httpd_req_t *req, const char *etag);
// 304 Not Modified without a body and with the headers of a revalidated JSON reply (set_json_headers() with `etag`:
// JSON type, X-Frame-Options, nosniff, "Cache-Control: no-cache", the ETag).  httpd task.
esp_err_t send_not_modified(httpd_req_t *req, const char *etag);
// Responses refused or cut since start because their document overflowed (/api/status "web.json_overflow").  Any task.
uint32_t json_overflow_count();
// JSON bodies refused since start because their parse ran out of memory (503; /api/status "web.json_nomem", A2-11).
// Any task.
uint32_t json_nomem_count();
// Sends {"error": message[, "field": field]} with `status`.
esp_err_t send_error(httpd_req_t *req, int status, const char *message, const char *field = nullptr);
// 302 to `location` (captive portal), no body, no caching.
esp_err_t send_redirect(httpd_req_t *req, const char *location);

// The access checks of the shared login, defined by web/auth.cpp since 0.9.30 (declared here so every handler has them;
// the rest of the login API is web/auth.h, docs/contract.md section 4.1).  httpd task.
// true = access allowed.  false = the refusal (403 for a request from another page, 401 before setup or without a
// valid session, 503 while the stored password is unreadable) is already sent – the handler returns.
bool require_auth(httpd_req_t *req);

// Read gate of the shared diagnostic reads (GET /api/logs, /api/memory, /api/memory/heap and the /api/ws handshake),
// defined by web/auth.cpp since 0.9.30: open once an administrator password is set, closed before setup and while the
// stored password is unreadable.  true = the read goes on; false = the handler refuses it: 401 (send_error,
// kReadRefusedText) for a GET, close 1008 for the WebSocket.  Sends nothing itself.  httpd task.
bool allow_read(httpd_req_t *req);

// Text of the 401 a shared read answers when allow_read() refuses it.
inline constexpr const char *kReadRefusedText = "wymagane logowanie";

// Cross-site guard alone (Origin and Sec-Fetch-Site), defined by web/auth.cpp since 0.9.30 and kept for compatibility:
// a new route uses require_everyday() (web/auth.h).  true = allowed; false = the 403 response is already sent.
bool require_same_origin(httpd_req_t *req);

// Receives the whole body (below `max` bytes, zero-terminated in `buf`).
// On error sends the response and returns false.
bool read_body(httpd_req_t *req, char *buf, size_t max, size_t &len);

// Receives and parses a JSON object body into a buffer of the declared size. On error sends 400/413/500/503.
bool read_json(httpd_req_t *req, JsonDocument &doc);
bool read_json(httpd_req_t *req, JsonDocument &doc, size_t max_body);

// Result of read_json_stream().
enum class StreamRead : std::uint8_t
{
  Ok = 0,    // `doc` holds the object
  Stopped,   // the observer stopped the body (the rest stays unread; the server drops it after the reply)
  TooBig,    // Content-Length at or above the limit; the body is dropped (drop_unread_body), so answer next
  BadJson,   // not valid JSON (or cut short)
  NotObject, // valid JSON, not an object
  Timeout,   // too many receive timeouts in a row, another wait would reach the request watchdog, or the whole-body
             // deadline passed
  NoMemory,  // the parse ran out of memory (503, counted in json_nomem_count(), A2-11)
  Lost,      // the connection closed: no reply can be sent
};

// Called with every piece of the body as it is received, before the parser reads it; true stops the body there.
using BodyObserver = bool (*)(void *ctx, const char *data, std::size_t len);

// Receives a JSON object body below `max_body` bytes piece by piece straight into the parser (Z-772): the pieces go
// through a buffer of cfg::kHttpStreamChunkBytes on the stack and `filter` keeps in `doc` only the members it names,
// so neither the whole body nor the dropped members are ever held.  `observe` (may be nullptr) sees every piece first
// and may stop the body.  Sends nothing: the caller answers (send_stream_error() for the errors).
StreamRead read_json_stream(httpd_req_t *req, JsonDocument &doc, const JsonDocument &filter, size_t max_body,
                            BodyObserver observe, void *ctx);
// Answers an error result of read_json_stream() like read_json() does (413, 400 „niepoprawny JSON”, 400
// „oczekiwany obiekt JSON”, 400 timeout, 503 „brak pamięci na przetworzenie zapytania”); Lost sends nothing.
// Returns ESP_OK (the handler's result).
esp_err_t send_stream_error(httpd_req_t *req, StreamRead result);

// Query parameter (?name=value) as a number; missing or malformed = `def`.
uint32_t query_u32(httpd_req_t *req, const char *name, uint32_t def);
// true = query parameter `name` is a non-zero number.
bool query_flag(httpd_req_t *req, const char *name);

// HTTP status line for `status` (unknown → 500).
const char *status_line(int status);

// Registers `route` with the server; a failure (no free handler slot, duplicate route) is logged with
// the method, the path and esp_err_to_name() (Z-159), so a missing route never goes unnoticed.  A route the web mode
// of the crash escalation leaves out (supervisor::web_mode() Minimal, crash_escalation::web_route_allowed) is not
// registered and counted apart (skipped_routes()); false then.  Called from the register_*() functions at server
// start (the task that starts the server).
bool register_route(httpd_handle_t server, const httpd_uri_t &route);

// A request refused with its body unread (Z-894): httpd_req_delete purges the rest in its own loop, one byte under the
// receive timeout at a time, so a large one has its read side shut (socket_budget::refuse_shuts_read).  Call before
// the reply.  httpd task.
void drop_unread_body(httpd_req_t *req);
// Number of routes register_route() registered successfully since boot (read by the server start, same task).
std::uint8_t registered_routes();
// Number of routes register_route() left out for the web mode since boot (same task).
std::uint8_t skipped_routes();
// Requests with a method other than GET handled since boot (state changes; the /api/status reply cache is not reused
// across one, Z-726).  httpd task only.
std::uint32_t state_generation();
// Requests after which the idle floor pacing paused the httpd task since boot (/api/status "web.paced", Z-726).
// httpd task only.
std::uint32_t paced_requests();

// One sample of the internal free RAM for the peak of the running request (the reply writer calls it around every
// chunk it sends and after every section; the route trampoline at the start and the end).  httpd task only.
void note_reply_free();

// A route with the largest drop of the internal free RAM during one of its requests since boot (Z-743): its path and
// method ("GET", "POST", ...) and the drop in bytes (0 before its first request).
struct RoutePeak
{
  const char *uri = nullptr;
  const char *method = nullptr;
  std::uint32_t peak = 0;
};
// Route `index` in registration order; false past the last registered route.  httpd task only.
bool route_peak(std::size_t index, RoutePeak &out);

} // namespace web
