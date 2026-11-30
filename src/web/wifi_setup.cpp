// Wi-Fi setup wizard routes (web/wifi_setup.h, docs/contract.md section 26).  Handlers run in the httpd task; the
// trial runs in the net task (net/wifi_trial.cpp).
//
// POST /api/wifi/setup   {ssid, password}: starts a trial (login, configuration AP only)            202 + GET body
// GET  /api/wifi/setup   the trial: state, reason, ssid, ip, hostname, apSsid, restartInS (open read, AP only)

#include "web/wifi_setup.h"

#include <atomic>
#include <cstring>

#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "net/net.h"
#include "net_wifi_trial.h"
#include "web/http_server.h"
#include "web/http_util.h"
#include "web_ap_setup.h"

namespace web
{

namespace
{

constexpr const char *kTag = "api";
// Refusal texts of the routes (Polish, the page shows them as they are).
constexpr const char *kNotOnApText = "kreator sieci działa tylko w sieci konfiguracyjnej urządzenia";
constexpr const char *kSsidText = "podaj nazwę sieci (1–32 znaki)";
constexpr const char *kPassText = "hasło sieci: puste albo 8–63 znaki lub 64 cyfry szesnastkowe";
constexpr const char *kBusyText = "próba połączenia już trwa";
constexpr const char *kNotOfferedText = "urządzenie jest już połączone z siecią";

// register_wifi_setup() ran (apSetup in GET /api/auth); written once by the httpd start, read by the handlers.
std::atomic<bool> s_registered{false};
// A store of the Saving credentials is queued or runs (wifi_setup_step); cleared by the work item.
std::atomic<bool> s_commit_queued{false};

// Fills `out` with the trial snapshot `t` and the names the page needs after the restart.
void fill_trial(JsonDocument &out, const net::WifiTrialStatus &t)
{
  const net::Status st = net::status();
  char ap[net::kApSsidCap] = {};
  // the AP exists only on boards with Wi-Fi (net/link/wifi_ap.cpp); without it the name stays empty (0.37.2)
  if constexpr (board::kFeatures.wifi)
  {
    net::ap_ssid(ap);
  }
  out["state"] = wifi_trial::state_name(t.state);
  out["reason"] = wifi_trial::reason_name(t.reason);
  out["ssid"] = static_cast<const char *>(t.ssid);
  out["ip"] = static_cast<const char *>(t.ip);
  out["hostname"] = static_cast<const char *>(st.hostname);
  out["apSsid"] = static_cast<const char *>(ap);
  out["restartInS"] = t.restart_in_s;
  out["stage"] = wifi_trial::stage_name(t.stage);
  out["remainingMs"] = t.remaining_ms;
  out["bssid"] = static_cast<const char *>(t.bssid);
  out["channel"] = t.channel;
  out["restartInMs"] = t.restart_in_ms;
}

// Sends the trial snapshot with `status`; 503 when the net lock was busy.
esp_err_t send_trial(httpd_req_t *req, int status)
{
  const net::WifiTrialStatus t = net::wifi_trial();
  if (!t.read)
  {
    return send_error(req, 503, "stan urządzenia chwilowo niedostępny");
  }
  JsonDocument out(psram::json());
  fill_trial(out, t);
  return send_json(req, status, out);
}

// POST /api/wifi/setup: login, the configuration AP, valid SSID and password; starts the trial.
esp_err_t handle_setup_post(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!arrived_on_config_ap(req))
  {
    return send_error(req, 403, kNotOnApText);
  }
  JsonDocument doc;
  if (!read_json(req, doc))
  {
    return ESP_OK;
  }
  const char *ssid = doc["ssid"] | "";
  const char *pass = doc["password"] | "";
  if (wifi_trial::check_ssid(ssid, std::strlen(ssid)) != wifi_trial::Refusal::None)
  {
    return send_error(req, 400, kSsidText, "ssid");
  }
  if (wifi_trial::check_password(pass, std::strlen(pass)) != wifi_trial::Refusal::None)
  {
    return send_error(req, 400, kPassText, "password");
  }
  switch (net::wifi_trial_start(ssid, pass))
  {
  case net::TrialStart::Busy:
    return send_error(req, 409, kBusyText);
  case net::TrialStart::NotOffered:
    return send_error(req, 409, kNotOfferedText);
  case net::TrialStart::Started:
    break;
  }
  LOGI(kTag, "Wi-Fi setup requested for '%s'", ssid);
  return send_trial(req, 202);
}

// GET /api/wifi/setup: open read on the configuration AP; a read while Restarting tells the net task the page saw it.
esp_err_t handle_setup_get(httpd_req_t *req)
{
  if (!arrived_on_config_ap(req))
  {
    return send_error(req, 403, kNotOnApText);
  }
  if (net::wifi_trial().state == wifi_trial::State::Restarting)
  {
    net::wifi_trial_seen();
  }
  return send_trial(req, 200);
}

// Work item of the httpd task: hands the Saving credentials to the product and reports the result to the net task;
// both copies are zeroed.  A busy lock leaves the store to the next wifi_setup_step().
void commit_work(void *)
{
  char ssid[33] = {};
  char pass[65] = {};
  if (net::wifi_trial_credentials(ssid, pass))
  {
    net::wifi_trial_stored(wifi_setup_commit(ssid, pass));
  }
  std::memset(pass, 0, sizeof pass);
  std::memset(ssid, 0, sizeof ssid);
  s_commit_queued.store(false);
}

} // namespace

// See web/wifi_setup.h.
void register_wifi_setup(httpd_handle_t server)
{
  static const httpd_uri_t kPost{"/api/wifi/setup", HTTP_POST, handle_setup_post, nullptr};
  static const httpd_uri_t kGet{"/api/wifi/setup", HTTP_GET, handle_setup_get, nullptr};
  register_route(server, kPost);
  register_route(server, kGet);
  s_registered.store(true);
}

// See web/wifi_setup.h.
void wifi_setup_auth_field(httpd_req_t *req, JsonDocument &doc)
{
  if (!s_registered.load())
  {
    return;
  }
  const net::Status st = net::status();
  ap_setup::Offer in;
  in.on_ap = arrived_on_config_ap(req);
  in.board_wifi = board::kNetOffer.wifi;
  in.uplink_wifi_or_none = st.uplink == net::Link::None || st.uplink == net::Link::WifiSta;
  in.uplink_up = st.uplink_up;
  in.trial_running = net::wifi_trial().state != wifi_trial::State::Idle;
  doc["apSetup"] = ap_setup::offered(in);
}

// See web/wifi_setup.h.
void wifi_setup_step()
{
  if (!s_registered.load() || net::wifi_trial().state != wifi_trial::State::Saving || s_commit_queued.exchange(true))
  {
    return;
  }
  if (!queue_httpd_work(commit_work, nullptr))
  {
    s_commit_queued.store(false);
  }
}

} // namespace web
