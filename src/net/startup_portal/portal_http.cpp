// startupPortal HTTP exchange of the portal task (plain http, no keep-alive): GET of the discovery ping or POST of the
// registration, with one deadline for connect, send and read (see startup_portal.h).  esp_http_client connects and
// sends; the answer is read from its socket here with select() slices of at most cfg::kPortalWorkerWaitMs and a
// watchdog feed per slice, parsed by portal_reg::HttpAnswerReader, so a peer dripping bytes or sending an endless
// header ends at the deadline (R02-03; esp_http_client_fetch_headers() restarts its timeout on every byte).

#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <esp_http_client.h>
#include <lwip/sockets.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "portal_http_answer.h"
#include "portal_reg.h"

namespace net::startup_portal
{

namespace
{

// "http://255.255.255.255:65535" plus the longest path ("/api/register/ping").
constexpr std::size_t kUrlCap = 32 + sizeof(portal_reg::kPingPath);
// "Bearer " plus the longest token.
constexpr std::size_t kAuthCap = 8 + portal_reg::kTokenMax;
// Receive and send buffers of the client (only the request passes through them; the answer is read from the socket).
constexpr int kClientBufferBytes = 512;

// Time left of `budget_ms` since `start_ms` (millis()); 0 when it has passed.
uint32_t time_left(uint32_t start_ms, uint32_t budget_ms)
{
  const uint32_t used = millis() - start_ms;
  return used < budget_ms ? budget_ms - used : 0;
}

// Gives the client the time left as its network timeout and feeds the watchdog before the next blocking call.
// False when the deadline has passed.
bool next_step(esp_http_client_handle_t c, uint32_t start_ms, uint32_t budget_ms)
{
  const uint32_t left = time_left(start_ms, budget_ms);
  if (left == 0)
  {
    return false;
  }
  supervisor::feed(supervisor::Task::Portal);
  return esp_http_client_set_timeout_ms(c, static_cast<int>(left)) == ESP_OK;
}

// Creates the client for `url` with the method and the headers (JSON body, Bearer token when set).  nullptr without
// memory.
esp_http_client_handle_t make_client(const char *url, bool post, const char *token, uint32_t budget_ms)
{
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
  cfg.timeout_ms = static_cast<int>(budget_ms);
  cfg.disable_auto_redirect = true;
  cfg.keep_alive_enable = false;
  cfg.buffer_size = kClientBufferBytes;
  cfg.buffer_size_tx = kClientBufferBytes;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (c == nullptr)
  {
    return nullptr;
  }
  if (post)
  {
    esp_http_client_set_header(c, "Content-Type", "application/json");
  }
  // The answer ends at the peer close when it carries no Content-Length.
  esp_http_client_set_header(c, "Connection", "close");
  if (token[0] != '\0')
  {
    char auth[kAuthCap];
    std::snprintf(auth, sizeof auth, "Bearer %s", token);
    esp_http_client_set_header(c, "Authorization", auth);
  }
  return c;
}

// Connects and sends the request with its body; each step bounded by the time left.  Returns 0 when sent, or a
// kPortal* value (the deadline passed: kPortalTimeout).
int16_t send_request(esp_http_client_handle_t c, const char *body, uint32_t start_ms, uint32_t budget_ms)
{
  const int body_len = body != nullptr ? static_cast<int>(std::strlen(body)) : 0;
  if (!next_step(c, start_ms, budget_ms))
  {
    return kPortalTimeout;
  }
  if (esp_http_client_open(c, body_len) != ESP_OK)
  {
    return time_left(start_ms, budget_ms) == 0 ? kPortalTimeout : kPortalConnect;
  }
  if (body_len > 0 && (!next_step(c, start_ms, budget_ms) || esp_http_client_write(c, body, body_len) != body_len))
  {
    return time_left(start_ms, budget_ms) == 0 ? kPortalTimeout : kPortalConnect;
  }
  return 0;
}

// Waits up to `ms` for data on socket `fd`.  True when readable (or an error to be seen by recv()).
bool wait_readable(int fd, uint32_t ms)
{
  fd_set rd;
  FD_ZERO(&rd);
  FD_SET(fd, &rd);
  timeval tv = {};
  tv.tv_sec = static_cast<time_t>(ms / 1000u);
  tv.tv_usec = static_cast<suseconds_t>((ms % 1000u) * 1000u);
  return select(fd + 1, &rd, nullptr, nullptr, &tv) > 0;
}

// Reads the answer from the client's socket into `reader` until it is done or bad, the peer closes, recv() fails or
// the deadline passes; every wait is at most cfg::kPortalWorkerWaitMs and followed by a watchdog feed.  Returns the
// HTTP status or kPortalTimeout / kPortalBadAnswer.
int16_t read_answer(esp_http_client_handle_t c, portal_reg::HttpAnswerReader &reader, uint32_t start_ms,
                    uint32_t budget_ms)
{
  const int fd = esp_http_client_get_socket(c);
  if (fd < 0)
  {
    return kPortalBadAnswer;
  }
  char buf[128];
  portal_reg::AnswerState st = portal_reg::AnswerState::NeedMore;
  while (st == portal_reg::AnswerState::NeedMore)
  {
    const uint32_t left = time_left(start_ms, budget_ms);
    if (left == 0)
    {
      return kPortalTimeout;
    }
    const bool readable = wait_readable(fd, left < cfg::kPortalWorkerWaitMs ? left : cfg::kPortalWorkerWaitMs);
    supervisor::feed(supervisor::Task::Portal);
    if (!readable)
    {
      continue;
    }
    const ssize_t r = recv(fd, buf, sizeof buf, MSG_DONTWAIT);
    if (r > 0)
    {
      st = reader.feed(buf, static_cast<std::size_t>(r));
    }
    else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK))
    {
      st = reader.finish();
    }
  }
  return st == portal_reg::AnswerState::Done ? static_cast<int16_t>(reader.status()) : kPortalBadAnswer;
}

} // namespace

// One exchange: the borrowed socket check, the client, the request and the answer; the socket is counted while the
// client exists.
HttpResult http_exchange(uint32_t ip, uint16_t port, const char *path, const char *body, const char *token,
                         uint32_t budget_ms, char *answer, std::size_t answer_cap)
{
  HttpResult result;
  answer[0] = '\0';
  if (!sockets::portal_socket_free())
  {
    sockets::failed(sockets::Service::Portal);
    result.status = kPortalNoSocket;
    return result;
  }
  char url[kUrlCap];
  std::snprintf(url, sizeof url, "http://%u.%u.%u.%u:%u%s", static_cast<unsigned>(ip >> 24),
                static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
                static_cast<unsigned>(ip & 0xffu), static_cast<unsigned>(port), path);
  const uint32_t start_ms = millis();
  esp_http_client_handle_t c = make_client(url, body != nullptr, token, budget_ms);
  if (c == nullptr)
  {
    result.status = kPortalNoMemory;
    return result;
  }
  sockets::opened(sockets::Service::Portal);
  result.status = send_request(c, body, start_ms, budget_ms);
  if (result.status == 0)
  {
    portal_reg::HttpAnswerReader reader(answer, answer_cap);
    result.status = read_answer(c, reader, start_ms, budget_ms);
    result.answer_len = result.status > 0 ? reader.body_len() : 0;
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  sockets::closed(sockets::Service::Portal);
  return result;
}

} // namespace net::startup_portal
