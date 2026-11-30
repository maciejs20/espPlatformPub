#pragma once

// Wi-Fi setup wizard routes (optional, since 0.31.0, op. 2026-11-20, docs/contract.md section 26): the page on the
// configuration AP tries new station credentials (POST /api/wifi/setup), follows the trial (GET /api/wifi/setup) and
// learns whether to offer the wizard (GET /api/auth apSetup).  The trial itself runs in the net task (net.h
// wifi_trial_*); the product stores working credentials through the hook wifi_setup_commit().

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstdint>

namespace web
{

// Registers POST and GET /api/wifi/setup (kWifiSetupRoutes) and turns on apSetup in GET /api/auth; called from the
// product's register_all_routes().  httpd task.
void register_wifi_setup(httpd_handle_t server);
constexpr std::uint8_t kWifiSetupRoutes = 2;

// Adds "apSetup" to the GET /api/auth reply of `req` once register_wifi_setup() ran (called by auth.cpp).  httpd task.
void wifi_setup_auth_field(httpd_req_t *req, JsonDocument &doc);

// Product hook (weak default wifi_setup_commit.cpp returns false): stores `ssid` and `pass` as the station network with
// DHCP; true = stored.  The net task already runs these credentials and restarts next, so the product notifies no
// listener.  httpd task (a work item queued by wifi_setup_step()).
bool wifi_setup_commit(const char *ssid, const char *pass);

// While the trial is in Saving, queues once the store of its credentials to the httpd task (credentials, the hook,
// net::wifi_trial_stored(), the copy zeroed).  The product's loop calls it every pass.  Any task.
void wifi_setup_step();

} // namespace web
