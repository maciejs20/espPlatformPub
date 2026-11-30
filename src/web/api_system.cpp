// System routes of the web API any product has (docs/api.md): restart, the log and the core dump; the product's own system
// routes are in api_panel_system.cpp.  Handlers run in the httpd task.
//
// POST   /api/reboot     restart after the reply is sent                (login)
// GET    /api/logs?since=<id>  incremental read of the log
// GET    /api/coredump   core dump from flash (raw image for esp-coredump) (login)
// DELETE /api/coredump   erases the dump                                (login)

#include <Arduino.h>
#include <esp_flash.h>
#include <sys/time.h>

#include <memory>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "core_clock.h"
#include "web/auth.h"
#include "web/http_util.h"
#include "web/routes.h"
#include "core/psram.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";
constexpr size_t kCoredumpChunk = 2048;

// POST /api/reboot (task httpd, login): answers {"ok": true}, then restarts through the supervisor.
esp_err_t handle_reboot(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument out(psram::json());
  out["ok"] = true;
  send_json(req, 200, out);
  supervisor::restart_later(supervisor::RestartReason::User, cfg::kRestartDelayAfterResponseMs);
  return ESP_OK;
}

// Callback of applog::read_since() (under the log lock): appends one entry to the JSON array in `ctx`.
void add_log_entry(const applog::Entry &e, void *ctx)
{
  JsonArray arr = *static_cast<JsonArray *>(ctx);
  JsonObject o = arr.add<JsonObject>();
  o["id"] = e.id;
  o["t"] = e.timestamp_ms;
  o["lvl"] = e.level;
  o["msg"] = JsonString(e.text, e.length);
}

// Adds the clock pair of the log reply (since 0.12.0): "epoch" = Unix time now (0 while the clock is not set) and
// "uptime_ms" = the log time base (millis()) when that second began, so the page turns an entry's "t" into a date and
// time (core_clock::log_clock()).
void add_log_clock(JsonDocument &doc)
{
  struct timeval tv = {};
  gettimeofday(&tv, nullptr);
  const core_clock::LogClock c =
      core_clock::log_clock(static_cast<int64_t>(tv.tv_sec), static_cast<int32_t>(tv.tv_usec), millis());
  doc["epoch"] = c.epoch;
  doc["uptime_ms"] = c.uptime_ms;
}

// GET /api/logs?since=<id> (task httpd): the entries from `since` on, at most cfg::kLogApiMaxEntries,
// with "next", the count of entries lost from the buffer and the clock pair (add_log_clock()).
esp_err_t handle_logs(httpd_req_t *req)
{
  if (!allow_read(req))
  {
    return send_error(req, 401, kReadRefusedText);
  }
  const uint32_t since = query_u32(req, "since", 0);
  JsonDocument doc(psram::json());
  JsonArray entries = doc["entries"].to<JsonArray>();
  uint32_t dropped = 0;
  const uint32_t next = applog::read_since(since, cfg::kLogApiMaxEntries, add_log_entry, &entries, &dropped);
  doc["next"] = next;
  doc["dropped"] = dropped;
  add_log_clock(doc);
  return send_json(req, 200, doc);
}

// GET /api/coredump (task httpd, session): streams the stored core dump from flash in chunks with the
// watchdog fed; 404 without a dump.  A session without the CSRF header: a plain download link sends none.
esp_err_t handle_coredump_get(httpd_req_t *req)
{
  if (!require_session_read(req))
  {
    return ESP_OK;
  }
  size_t addr = 0;
  size_t size = 0;
  if (!supervisor::coredump_info(addr, size))
  {
    return send_error(req, 404, "brak zrzutu pamięci");
  }
  // SRAM: esp_flash_read czyta flash bez kopii przez bufor pośredni.
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kCoredumpChunk]);
  if (!buf)
  {
    return send_error(req, 500, "brak pamięci");
  }
  supervisor::WdtRequestGuard wdt("http_coredump");
  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"coredump.bin\"");
  set_security_headers(req);
  for (size_t off = 0; off < size; off += kCoredumpChunk)
  {
    const size_t n = size - off < kCoredumpChunk ? size - off : kCoredumpChunk;
    if (esp_flash_read(nullptr, buf.get(), addr + off, n) != ESP_OK ||
        httpd_resp_send_chunk(req, reinterpret_cast<const char *>(buf.get()), static_cast<ssize_t>(n)) != ESP_OK)
    {
      LOGE(kTag, "core dump download aborted at %u B", static_cast<unsigned>(off));
      httpd_resp_send_chunk(req, nullptr, 0);
      return ESP_FAIL;
    }
    wdt.feed();
  }
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// DELETE /api/coredump (task httpd, login): erases the stored core dump.
esp_err_t handle_coredump_delete(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!supervisor::coredump_erase())
  {
    return send_error(req, 500, "usunięcie zrzutu nieudane");
  }
  LOGI(kTag, "core dump erased");
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

} // namespace

// Registers the restart and log routes on the server (called once from the route registration).
void register_system(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/reboot", HTTP_POST, handle_reboot, nullptr},
      {"/api/logs", HTTP_GET, handle_logs, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
}

// Registers the core dump routes on the server (called once from the route registration).
void register_coredump(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/coredump", HTTP_GET, handle_coredump_get, nullptr},
      {"/api/coredump", HTTP_DELETE, handle_coredump_delete, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
}

} // namespace web
