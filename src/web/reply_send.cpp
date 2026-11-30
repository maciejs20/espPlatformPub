// Bounded socket send of every HTTP reply (reply_send.h, Z-232) and of the WebSocket frames of the status push; the
// decisions are in lib/web/web_load.
//
// The server's own send blocks in lwip_send: lwIP ends a timed-out write only from its 1 s TCP poll, and a partial
// write counts as success, so httpd_send_all starts a new full wait for the rest.  With the request watchdog unfed,
// two such waits pass its limit, and a slow client restarts the device without any wait timing out.  Here every
// attempt uses MSG_DONTWAIT, which never reaches the wait of lwip_netconn_do_write, and the wait is a select on the
// socket.
// Web server task only.

#include "web/reply_send.h"

// Arduino first: its IPAddress.h declares INADDR_NONE, which lwip/sockets.h defines as a macro.
#include <Arduino.h>
#include <esp_timer.h>
#include <lwip/sockets.h>

#include <cerrno>
#include <cstdint>

#include "app/app_config.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "web_load.h"

namespace web
{
namespace
{

constexpr const char *kTag = "http";
constexpr std::uint32_t kStallLimitMs = cfg::kHttpSendTimeoutS * 1000u;
// One stall follows a feed and ends the reply, so a stalled client alone can never reach the request watchdog.
static_assert(kStallLimitMs < cfg::kWdtTimeoutMs, "a stalled send must end before the request watchdog");

// The session whose client stalled; written and read by the web server task only.
web_load::StalledSession s_stalled;

// Milliseconds since start, wide enough for one send.
std::uint32_t now_ms()
{
  return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

// One attempt without waiting; `n` receives what send() returned.
web_load::SendAttempt try_send(int fd, const char *buf, size_t len, int flags, ssize_t &n)
{
  n = send(fd, buf, len, flags | MSG_DONTWAIT);
  if (n >= 0)
  {
    return web_load::SendAttempt::Accepted;
  }
  return errno == EAGAIN || errno == EWOULDBLOCK ? web_load::SendAttempt::Full : web_load::SendAttempt::Failed;
}

// Waits up to `wait_ms` for room in the send buffer; false on a select error.
bool wait_room(int fd, std::uint32_t wait_ms)
{
  fd_set wr;
  FD_ZERO(&wr);
  FD_SET(fd, &wr);
  timeval tv = {};
  tv.tv_sec = static_cast<time_t>(wait_ms / 1000);
  tv.tv_usec = static_cast<suseconds_t>((wait_ms % 1000) * 1000);
  return select(fd + 1, nullptr, &wr, nullptr, &tv) >= 0;
}

// Send function of a session (httpd_send_func_t): the bytes the socket took, or the error httpd expects.  A send
// begins after the handler made its data, so it feeds the watchdog once; the wait then runs unfed and ends the reply
// at the limit.  lwIP raises the socket's writable event only when room returns, so the loop does not spin.
int bounded_send(httpd_handle_t, int fd, const char *buf, size_t len, int flags)
{
  if (buf == nullptr)
  {
    return HTTPD_SOCK_ERR_INVALID;
  }
  if (s_stalled.is(fd))
  {
    return HTTPD_SOCK_ERR_TIMEOUT;
  }
  supervisor::feed_request();
  const std::uint32_t started = now_ms();
  for (;;)
  {
    ssize_t n = -1;
    const web_load::SendAttempt attempt = try_send(fd, buf, len, flags, n);
    const std::uint32_t stalled_ms = now_ms() - started;
    switch (web_load::send_next(attempt, stalled_ms, kStallLimitMs))
    {
    case web_load::SendNext::Return:
      if (n > 0)
      {
        supervisor::feed_request();
      }
      return static_cast<int>(n);
    case web_load::SendNext::Failed:
      return HTTPD_SOCK_ERR_FAIL;
    case web_load::SendNext::TimedOut:
      s_stalled.mark(fd);
      LOGW(kTag, "client fd %d took nothing for %lu ms, reply cut", fd, static_cast<unsigned long>(stalled_ms));
      return HTTPD_SOCK_ERR_TIMEOUT;
    case web_load::SendNext::Wait:
      if (!wait_room(fd, web_load::send_wait_ms(stalled_ms, kStallLimitMs)))
      {
        return HTTPD_SOCK_ERR_FAIL;
      }
      break;
    }
  }
}

} // namespace

// See reply_send.h.
void reply_send_install(httpd_handle_t server, int fd)
{
  const esp_err_t err = httpd_sess_set_send_override(server, fd, &bounded_send);
  if (err != ESP_OK)
  {
    LOGE(kTag, "bounded send not set on fd %d: %s", fd, esp_err_to_name(err));
  }
}

// See reply_send.h.
bool reply_send_stalled(int fd)
{
  return s_stalled.is(fd);
}

// See reply_send.h.
void reply_send_forget(int fd)
{
  s_stalled.forget(fd);
}

// See reply_send.h.  The same attempts and waits as bounded_send(), looped over the rest of the buffer; an attempt
// that took no byte counts as a full buffer, so the loop always waits or ends.
WholeSend reply_send_whole(int fd, const char *buf, size_t len, std::uint32_t started_ms)
{
  size_t done = 0;
  while (done < len)
  {
    ssize_t n = -1;
    web_load::SendAttempt attempt = try_send(fd, buf + done, len - done, 0, n);
    if (attempt == web_load::SendAttempt::Accepted && n <= 0)
    {
      attempt = web_load::SendAttempt::Full;
    }
    const std::uint32_t elapsed_ms = now_ms() - started_ms;
    switch (web_load::send_next(attempt, elapsed_ms, kStallLimitMs))
    {
    case web_load::SendNext::Return:
      done += static_cast<size_t>(n);
      supervisor::feed_request();
      break;
    case web_load::SendNext::Failed:
      return WholeSend::Failed;
    case web_load::SendNext::TimedOut:
      return WholeSend::Stalled;
    case web_load::SendNext::Wait:
      if (!wait_room(fd, web_load::send_wait_ms(elapsed_ms, kStallLimitMs)))
      {
        return WholeSend::Failed;
      }
      break;
    }
  }
  return WholeSend::Sent;
}

// See reply_send.h.
bool reply_send_room(int fd)
{
  fd_set wr;
  FD_ZERO(&wr);
  FD_SET(fd, &wr);
  timeval tv = {};
  return select(fd + 1, nullptr, &wr, nullptr, &tv) > 0;
}

// See reply_send.h.
std::uint32_t reply_send_now_ms()
{
  return now_ms();
}

} // namespace web
