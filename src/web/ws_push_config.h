#pragma once

// Contract of the WebSocket status push (docs/contract.md section 16): the constants a product sets and the two
// hooks it defines.  A product opts in with its header web/ws_product.h, which includes this one and defines
// `inline constexpr web::WsPushConfig web::kWsPush{...}`, `bool web::ws_push_enabled()` and declares
// `void web::ws_push_status(JsonReply &)`; web/ws_push.h picks that header when it exists, else the push is off.
//
// Threads: the constants are compile-time; the hooks run in the web server task only.

#include <cstddef>
#include <cstdint>

#include "web/json_reply.h"

namespace web
{

// The product's constants of the push.  `enabled` false (the default of a product without web/ws_product.h): no
// route, no client, none of the push code linked (every call sits under `if constexpr`).
struct WsPushConfig
{
  bool enabled = false;               // the push exists in this image (compile time)
  std::uint32_t push_interval_ms = 0; // time between two pushes while a client is connected
  std::uint8_t max_clients = 0;       // cap of connected clients (ws_push::cap_fits() against the web client limit)
  std::size_t max_payload_bytes = 0;  // largest status document pushed; a larger one is not pushed (logged once)
  std::uint32_t ping_ms = 0;          // a client silent this long since its last frame gets a ping
  std::uint32_t timeout_ms = 0;       // a client silent this long is dropped (above ping_ms)
};

// Product hook: the run-time switch, read at every handshake and before every push.  false refuses new clients
// (close code 1001) and closes the connected ones at the next push; ws_push_close_all() closes them at once.
bool ws_push_enabled();

// Product hook: writes the status document into `r`, the same builder as the product's GET /api/status (one source of
// the JSON); `r` is a capture reply (JsonReply::Capture), so the builder must only use the section writes.
void ws_push_status(JsonReply &r);

} // namespace web
