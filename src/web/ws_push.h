#pragma once

// WebSocket push of the device status (operator 2026-11-02, docs/contract.md section 16): GET /api/ws upgrades to a
// WebSocket; the server then sends the product's GET /api/status document as a text frame every
// kWsPush.push_interval_ms to each connected client, instead of the page polling.  The page falls back to polling
// when the socket fails, is refused or closes (web/js/push.js).
//
// Thin header, compiled in every image: the product's constants come from web/ws_product.h when the product has one,
// else kWsPush is off and every call below must sit under `if constexpr (web::kWsPush.enabled)` (its definitions in
// ws_push.cpp are then not linked; a product may leave that file out of its build).
//
// Threads: every frame is sent by the web server task (handshake, client frames and the queued push and close work
// items); the app loop only decides when a push is due (ws_push_step()).  Decisions: lib/web/web_ws_push.

#include <cstdint>

#include "web/ws_push_config.h"

#if __has_include("web/ws_product.h")
#include "web/ws_product.h"
#else
namespace web
{
// No product header: the push is off.
inline constexpr WsPushConfig kWsPush{};
} // namespace web
#endif

namespace web
{

// Queues a push to the web server task when one is due (a client connected or joined, the interval passed, no push
// queued).  App loop, every pass; `now_ms` = millis().
void ws_push_step(std::uint32_t now_ms);

// Closes every connected client (close code 1001) through a work item of the web server task; for the product when
// its switch turns off.  Any task; a call while one is queued does nothing.
void ws_push_close_all();

// Connected clients now.  Any task.
std::uint8_t ws_push_clients();

// Forgets the client of socket `fd` when its session closes (the server's close hook).  Web server task.
void ws_push_forget(int fd);

} // namespace web
