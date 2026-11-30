// Clock routes of the web API any product may register (docs/contract.md 7.3) and the time status object of the
// product's status reply.  Handlers run in the httpd task; SNTP itself is only touched by the net task.
//
// POST   /api/time/sync   asks the net task to restart SNTP once ("sync now")              (login)

#include "web/api_time.h"

#include <ctime>

#include "core/log.h"
#include "core/psram.h"
#include "core_clock.h"
#include "net/net.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";

// POST /api/time/sync (task httpd, login): 409 while no uplink has an address (no NTP server can answer); otherwise
// posts the request to the net task and answers {"ok": true} at once; the sync result shows later in the time status
// (last_sync_epoch).
esp_err_t handle_time_sync(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!net::status().uplink_up)
  {
    return send_error(req, 409, "brak połączenia z siecią, synchronizacja czasu niemożliwa");
  }
  net::request_time_sync();
  LOGI(kTag, "time sync requested");
  JsonDocument out(psram::json());
  out["ok"] = true;
  return send_json(req, 200, out);
}

} // namespace

// See web/api_time.h.
void fill_time_status(JsonObject o)
{
  const net::Status n = net::status();
  char buf[24];
  const bool synced = net::local_time(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S");
  o["synced"] = synced;
  o["source"] = core_clock::time_source_name(n.time_source);
  if (synced)
  {
    o["local"] = static_cast<const char *>(buf);
  }
  o["epoch"] = core_clock::api_epoch(static_cast<int64_t>(std::time(nullptr)));
  o["last_sync_epoch"] = n.last_sync_epoch;
}

// Registers the clock route on the server (kTimeRoutes; called from the product's register_all_routes()).
void register_time(httpd_handle_t server)
{
  static const httpd_uri_t route = {"/api/time/sync", HTTP_POST, handle_time_sync, nullptr};
  register_route(server, route);
}

} // namespace web
