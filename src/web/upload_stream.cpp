// Shared plumbing of the image uploads (upload_stream.h): the single upload slot, the session with its sleep inhibit
// and screen overlay, the chunked body receive and the rejection answers.

#include "web/upload_stream.h"

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "app/app_config.h"
#include "core/log.h"
#include "web/hooks.h"
#include "web/http_util.h"

namespace web
{

namespace
{

constexpr const char *kTag = "ota";
// Room for a Polish rejection text with the ESP-IDF error name in brackets.
constexpr std::size_t kIdfErrorTextMax = 128;

// True while an upload runs (written by httpd handlers; exchange in SRAM, project rules).
std::atomic<bool> s_busy{false};

} // namespace

// Atomic exchange: the first caller wins.
bool upload_try_begin()
{
  return !s_busy.exchange(true);
}

// No sleep during the upload, screen awake; the overlay at 0 % for the firmware upload.
UploadSession::UploadSession(bool screen) : screen_(screen)
{
  upload_inhibit_sleep(true);
  if (screen_)
  {
    upload_progress(0);
  }
}

// See the class comment; runs on every return of the handler.  httpd task.
UploadSession::~UploadSession()
{
  if (screen_ && !success_)
  {
    upload_finished(false);
  }
  if (!(success_ && keep_inhibit_))
  {
    upload_inhibit_sleep(false);
    s_busy.store(false);
  }
  // Otherwise a restart follows: the slot stays taken until it, so a second upload in the restart delay cannot erase
  // the slot just set for boot (esp_ota_get_next_update_partition() still names it).
}

// Success overlay (firmware) and the inhibit choice.
void UploadSession::succeeded(bool keep_inhibit)
{
  success_ = true;
  keep_inhibit_ = keep_inhibit;
  if (screen_)
  {
    upload_finished(true);
  }
}

// Only a changed percentage reaches the screen; the log every 10 %.
void UploadSession::progress(std::size_t received, std::size_t total)
{
  const int pct = static_cast<int>((100ULL * received) / total);
  if (pct == last_pct_)
  {
    return;
  }
  if (screen_)
  {
    upload_progress(pct);
  }
  if (pct / 10 != last_pct_ / 10)
  {
    LOGI(kTag, "%d%% (%u/%u B)", pct, static_cast<unsigned>(received), static_cast<unsigned>(total));
  }
  last_pct_ = pct;
}

// Bounded receive loop: a timeout is retried at most cfg::kHttpBodyRecvRetries times in a row.
Recv receive_chunk(httpd_req_t *req, std::uint8_t *buf, std::size_t received, std::size_t total, std::size_t &fill,
                   supervisor::WdtRequestGuard &wdt)
{
  fill = 0;
  std::uint32_t timeouts = 0;
  while (fill < cfg::kOtaChunkBytes && received + fill < total)
  {
    const std::size_t want = std::min(cfg::kOtaChunkBytes - fill, total - received - fill);
    const int r = httpd_req_recv(req, reinterpret_cast<char *>(buf + fill), want);
    wdt.feed();
    if (r == HTTPD_SOCK_ERR_TIMEOUT)
    {
      if (++timeouts > cfg::kHttpBodyRecvRetries)
      {
        return Recv::Timeout;
      }
      continue;
    }
    if (r <= 0)
    {
      LOGE(kTag, "connection lost after %u B", static_cast<unsigned>(received + fill));
      return Recv::Lost;
    }
    timeouts = 0;
    fill += static_cast<std::size_t>(r);
  }
  return Recv::Ok;
}

// Log line and JSON error.
esp_err_t upload_fail(httpd_req_t *req, int status, const char *msg, const char *field)
{
  LOGE(kTag, "update rejected: %s", msg);
  return send_error(req, status, msg, field);
}

// The IDF error name in brackets after the Polish text.
esp_err_t upload_fail_idf(httpd_req_t *req, int status, const char *what, esp_err_t err)
{
  char text[kIdfErrorTextMax];
  std::snprintf(text, sizeof text, "%s (%s)", what, esp_err_to_name(err));
  return upload_fail(req, status, text);
}

// A vanished client gets no response.
esp_err_t upload_recv_failed(httpd_req_t *req, Recv r)
{
  return r == Recv::Timeout ? upload_fail(req, 400, "przekroczony czas odbioru danych") : ESP_FAIL;
}

} // namespace web
