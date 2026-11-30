// Periodic statistics of the configuration AP (since 0.32.0, contract section 27; diagnosis of AP stalls): while at
// least one client is on the AP, one line every cfg::kApStatsPeriodMs with the clients and their signal, the channel,
// the power save and the internal heap (lib/net/net_ap_log format_stats), then with cfg::kApStatsDump the driver's own
// buffer and power save statistics (lines under the tag `wifi`).  Built only on boards with the feature `wifi`.  Net
// task only.

#include "net/internal/state.h"

#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>

#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "net_ap_log.h"
#include "net_text.h"

namespace net::internal
{

namespace
{

// The period runs (a client is on the AP) and its start; the dump failure is warned once per boot.  Net task only.
bool s_timing = false;
uint32_t s_period_start = 0;
bool s_dump_failed_logged = false;

// Builds and logs one statistics line, then the driver dump when switched on.
void log_stats()
{
  wifi_sta_list_t sta = {};
  if (esp_wifi_ap_get_sta_list(&sta) != ESP_OK)
  {
    sta.num = 0;
  }
  ap_log::StatsClient clients[ESP_WIFI_MAX_CONN_NUM];
  const size_t n = static_cast<size_t>(sta.num) < ESP_WIFI_MAX_CONN_NUM ? static_cast<size_t>(sta.num)
                                                                         : ESP_WIFI_MAX_CONN_NUM;
  for (size_t i = 0; i < n; ++i)
  {
    std::memcpy(clients[i].mac, sta.sta[i].mac, sizeof clients[i].mac);
    clients[i].rssi = sta.sta[i].rssi;
  }
  wifi_ps_type_t ps = WIFI_PS_NONE;
  ap_log::Stats st;
  st.clients = static_cast<uint8_t>(n);
  st.channel = static_cast<uint8_t>(WiFi.channel());
  st.ps = esp_wifi_get_ps(&ps) == ESP_OK ? net_text::ps_name(static_cast<uint8_t>(ps)) : "?";
  st.heap_free = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  st.heap_largest = static_cast<uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  char line[ap_log::kStatsCap];
  ap_log::format_stats(st, clients, n, line, sizeof line);
  LOGI(kTag, "%s", line);
  if constexpr (cfg::kApStatsDump)
  {
    const esp_err_t err = esp_wifi_statis_dump(WIFI_STATIS_BUFFER | WIFI_STATIS_PS);
    if (err != ESP_OK && !s_dump_failed_logged)
    {
      LOGW(kTag, "Wi-Fi statistics dump failed: %s", esp_err_to_name(err));
      s_dump_failed_logged = true;
    }
  }
}

} // namespace

// See state.h: the period starts with the first client and resets at 0 clients and when the AP stops.
void ap_stats_step(uint32_t now)
{
  if constexpr (cfg::kApStatsPeriodMs == 0)
  {
    return;
  }
  if (!s_ctx.ap_on || WiFi.softAPgetStationNum() == 0)
  {
    s_timing = false;
    return;
  }
  if (!s_timing)
  {
    s_timing = true;
    s_period_start = now;
    return;
  }
  if (now - s_period_start >= cfg::kApStatsPeriodMs)
  {
    s_period_start = now;
    log_stats();
  }
}

} // namespace net::internal
