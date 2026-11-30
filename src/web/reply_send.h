#pragma once

// Bounded socket send of every HTTP reply (Z-232), installed per session in place of the blocking send of the server:
// esp_http_server, JSON replies, page files, downloads.  Each wait for room in the send buffer ends after
// cfg::kHttpSendTimeoutS; then the reply is cut, later sends of the session fail at once and the session closes.  The
// request watchdog is fed when a send begins and when the socket takes bytes, never during a wait.  The WebSocket
// frames of the status push go through reply_send_whole() with the same limit.
// Web server task only.

#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

namespace web
{

// Makes the bounded send the send function of session `fd` (from the server's session open hook).
void reply_send_install(httpd_handle_t server, int fd);

// True when the client of `fd` stalled during the current reply, so its session must close.
bool reply_send_stalled(int fd);

// Forgets the stall of `fd` when its session closes.
void reply_send_forget(int fd);

// Result of reply_send_whole().
enum class WholeSend : std::uint8_t
{
  Sent,    // every byte went to the socket
  Stalled, // the socket took nothing for the rest of the send limit
  Failed,  // a socket error: the connection is gone
};

// Sends all `len` bytes of `buf` on `fd` outside a reply (a WebSocket frame of the status push, ws_push.cpp): partial
// writes go on with the rest; the waits share one limit of cfg::kHttpSendTimeoutS from `started_ms` (milliseconds
// since start, esp_timer), so a frame sent in two parts never waits longer than that in all.  Feeds the live request
// guards when the socket takes bytes.  Does not mark the session stalled; the caller closes it.
WholeSend reply_send_whole(int fd, const char *buf, size_t len, std::uint32_t started_ms);

// True when the send buffer of `fd` has room now (a select without waiting): a client whose earlier frame still fills
// it is too slow for the next one.
bool reply_send_room(int fd);

// Milliseconds since start on the clock of reply_send_whole().
std::uint32_t reply_send_now_ms();

} // namespace web
