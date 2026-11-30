#pragma once

// Shared administrator login of the web panel (web-auth.md, docs/contract.md section 4.1, since 0.9.30): the routes
// GET /api/auth, POST /api/setup, /api/login, /api/logout, /api/password, the access checks of every route and the
// setup gate of the route trampoline.  Logic in lib/web/web_session; here the mbedTLS primitives and HTTP.  The
// product supplies only its password store (auth_backend()) and extra /api/auth fields (auth_extra()).
// require_auth(), allow_read() and require_same_origin() are declared in web/http_util.h and defined here.
// httpd task unless noted; sessions live in RAM and end at restart (signing key per boot).

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstdint>
#include <string_view>

#include "web_session.h"

namespace web
{

// Registers the five login routes (kAuthRoutes in web/routes.h); called from the product's register_all_routes().
void register_auth(httpd_handle_t server);

// Everyday operation (web-auth.md): no session, but the CSRF check.  true = go on; false = refusal sent.
bool require_everyday(httpd_req_t *req);

// A GET behind the login (e.g. the core dump download): a valid session, no CSRF header (a plain link sends none).
// true = go on; false = refusal sent.
bool require_session_read(httpd_req_t *req);

// Whether the request carries a valid session cookie.  Sends nothing.
bool has_session(httpd_req_t *req);

// The setup gate of the route trampoline (web/http_util.cpp, after host_guard): an open-read /api/ route
// (web_session::route_access) before the first password or while the store is unreadable gets the refusal (401 or
// 503) and its handler is not called.  true = go on; false = refusal sent, `result` holds the send result.
bool setup_gate(httpd_req_t *req, esp_err_t &result);

// Hashes `password` (no password rule) for a product migrating an older stored password; any task, no lock (pure
// computation and the hardware random source).  false when mbedTLS refuses.
bool hash_stored_password(std::string_view password, web_session::StoredHash &out);

// Backup restore (Z-915 decision 2): saves `hash` through the store (its RAM copy stays right), ends every session and
// sets a new session cookie on this reply, as a password change does.  false, nothing changed, when the store refuses
// the write; true with the store changed but no cookie when the new session could not be created.
bool replace_password_hash(httpd_req_t *req, const web_session::StoredHash &hash);

// Counters of the login module since boot (refused = every refusal it sent, failed = wrong password at login or
// password change, locked = 429 answers).  Any task.
struct AuthCounters
{
  uint32_t refused;
  uint32_t failed;
  uint32_t locked;
};
AuthCounters auth_counters();

// Product hooks, link-time (docs/contract.md section 4).
// The store of the administrator hash (NVS on the device); called once, at the first request.
web_session::HashBackend auth_backend();
// Extra fields of the GET /api/auth reply (may add nothing).
void auth_extra(JsonDocument &doc);
// The administrator password in clear text, right after it proved right or was stored: a setup, a login and a
// password change (since 0.24.0), never a backup restore.  For a product that derives a key from it (e.g. the
// configuration AP key); it must not keep, log or send `password`.  Runs under the login's watchdog guard, so it may
// take a hash of a few hundred ms; the reply waits for it.  May do nothing.
void auth_password_known(std::string_view password);
// Optional (since 0.33.0; weak default false in auth_unreadable.cpp): true = a stored hash that cannot be read (read
// error, value of another size) counts as no password, setup opens and writes a fresh hash over it; false = fail
// closed (503 until a read succeeds).  Any task; a constant answer, read once at the first request.
bool auth_unreadable_opens_setup();

} // namespace web
