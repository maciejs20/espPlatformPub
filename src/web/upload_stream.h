#pragma once

// Shared plumbing of the two image uploads of the web API (internal to web/): POST /api/ota (firmware, ota.cpp) and
// POST /api/ota/assets (assets partition, ota_assets.cpp).  One upload at a time across both routes (a second one
// gets 409), no sleep while it runs, the body received in cfg::kOtaChunkBytes chunks with a bounded number of
// receive timeouts and the request watchdog fed per receive, and the rejection answer with its log line.
//
// Threads: httpd handlers only.  Invariant: the busy flag is taken by upload_try_begin() and freed only by the
// destructor of the UploadSession built right after it.

#include <esp_err.h>
#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

#include "core/supervisor.h"

namespace web
{

// Takes the single upload slot; false when an upload already runs (answer 409).
bool upload_try_begin();

// One running upload (RAII): no sleep and the screen awake while it runs; with `screen` the firmware progress
// overlay shows it (the firmware upload only: its success overlay stays until the restart).  The destructor ends
// the overlay with a failure unless succeeded() was called; unless the upload succeeded and a restart follows
// (keep_inhibit) it lifts the sleep inhibit and frees the upload slot (with a restart following, both stay until it).
class UploadSession
{
public:
  explicit UploadSession(bool screen);
  ~UploadSession();
  UploadSession(const UploadSession &) = delete;
  UploadSession &operator=(const UploadSession &) = delete;

  // The upload succeeded: the screen shows the success; `keep_inhibit` keeps the panel awake for the restart.
  void succeeded(bool keep_inhibit);
  // Shows the changed percentage of `received` of `total` on the screen (with `screen`) and logs every 10 %.
  void progress(std::size_t received, std::size_t total);

private:
  bool screen_;
  bool success_ = false;
  bool keep_inhibit_ = false;
  int last_pct_ = -1;
};

// Result of receiving one chunk of the request body.
enum class Recv : std::uint8_t
{
  Ok,      // the chunk is full (or the body ended)
  Timeout, // more than cfg::kHttpBodyRecvRetries receive timeouts in a row
  Lost,    // the client closed the connection
};

// Fills `buf` with the next chunk: cfg::kOtaChunkBytes, or what is left of `total` after `received` (the header
// check sees the first chunk whole).  `fill` = bytes read.  Feeds the request watchdog per receive.
Recv receive_chunk(httpd_req_t *req, std::uint8_t *buf, std::size_t received, std::size_t total, std::size_t &fill,
                   supervisor::WdtRequestGuard &wdt);

// Logs the rejection and sends it with `status`; `field` names what the client can change.  Returns the send result.
esp_err_t upload_fail(httpd_req_t *req, int status, const char *msg, const char *field = nullptr);

// Rejection after a failed ESP-IDF call: the Polish `what` with the IDF error name in brackets.
esp_err_t upload_fail_idf(httpd_req_t *req, int status, const char *what, esp_err_t err);

// Answer to a broken receive: 400 for a timeout, nothing (ESP_FAIL) for a vanished client.
esp_err_t upload_recv_failed(httpd_req_t *req, Recv r);

} // namespace web
