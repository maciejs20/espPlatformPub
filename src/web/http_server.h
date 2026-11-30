#pragma once

// Serwer WWW panelu (esp_http_server z ESP-IDF).
//
// Działa we własnym zadaniu "httpd" na rdzeniu 0 – obsługa WWW nie blokuje
// interfejsu ekranowego (rdzeń 1). Zapytania są obsługiwane po kolei;
// odbiór i wysyłka mają limity czasu (cfg::kHttpRecvTimeoutS/SendTimeoutS),
// a długie handlery (OTA, zrzut pamięci, autotest) są pilnowane przez
// watchdog (supervisor::WdtRequestGuard).

#include <cstdint>

#include <esp_http_server.h>

#include "captive_host.h"

namespace web
{

// Starts the server on its own task with the limits of app_config.h and registers every route; false when it did not
// start (reported to the supervisor).  Once, after the TCP/IP stack is up.
bool start();
// True while the server runs.  Any task.
bool running();
// Closes web sessions above the client limit of the socket budget (core/sockets.h, TFTP hand-over).  Application
// loop only.
void apply_client_limit();
// While a new image waits for confirmation: queues a probe to the server task every cfg::kOtaWebProbeMs; the task then
// reports to supervisor::note_http_alive() (Z-896).  App loop.
void liveness_step();
// Activity of the client session on socket `fd` for the LRU choice of the TFTP window (Z-584): `begin` true when a
// request of it starts, false when its handler returned.  httpd task only (the route trampoline of register_route).
void note_session_request(int fd, bool begin);
// DNS-rebinding guard of every request (op. 2026-11-06, audit W-06; captive::guard_host): true when the Host header
// names the device by one of its own names or the path is under /health (startupPortal probe), so the route may run.
// Otherwise the reply is sent and `result` set: a GET with a foreign name on the configuration AP is redirected to
// the setup page, anything else gets 403.  Called by the route trampoline of register_route.  httpd task only.
bool host_guard(httpd_req_t *req, esp_err_t &result);
// Optional product hook (contract section 4.1): true when Host header `host` names one of the product's extra allowed
// names (a product setting of extra host names), so the guard serves a request it would refuse or redirect.
// Weak default false (host_allowed_extra.cpp).  httpd task; the product locks its own data.
bool host_allowed_extra(const char *host);
// The verdict of that guard without a reply (a refusal logged once per boot); the WebSocket handshake, whose 101 is
// already sent, answers a refusal with a close frame.  httpd task only.
captive::HostVerdict host_verdict(httpd_req_t *req);
// True when request `req` arrived on the configuration AP (its local address is the AP address); always false on a
// board without Wi-Fi.  httpd task (since 0.31.0, the Wi-Fi setup wizard, docs/contract.md section 26).
bool arrived_on_config_ap(httpd_req_t *req);
// Runs `fn(arg)` in the httpd task (httpd_queue_work), between requests.  false (logged) without a server or when the
// queue refuses it.  Any task.
bool queue_httpd_work(void (*fn)(void *arg), void *arg);
// Marks the session on socket `fd` as a WebSocket client of the status push (ws_push.cpp, after its handshake): from
// then on it is never closed as idle or overdue, never chosen to make room for a new session or for the window limit,
// and kept above the plain sessions in the server's own LRU purge.  httpd task only; only with web::kWsPush.enabled.
void note_session_websocket(int fd);
// Closes the session on socket `fd` (httpd_sess_trigger_close, the close runs later in the httpd task); false
// (logged) without a server or when the close cannot be queued.  httpd task (status push).
bool close_session(int fd);
// Frees the screen preview snapshot after cfg::kScreenSnapshotIdleFreeMs without use (Z-187 c), through a work item
// of the httpd task.  Defined in api_screen.cpp, built only with the display feature: call it inside
// `if constexpr (board::kFeatures.display)` (rule G3).  App loop.
void screen_idle_step(uint32_t now);
// Frees the kept /api/status reply once it is older than cfg::kStatusCacheMs (Z-726), through a work item of the
// httpd task.  Defined in api_status.cpp.  App loop.
void status_cache_step(uint32_t now);

} // namespace web
