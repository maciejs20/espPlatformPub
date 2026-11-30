// The one Wi-Fi mode function of the net module (since 0.32.0, contract section 27): every mode change of the station
// and AP drivers and of the radio scans goes through wifi_mode_set(), which logs it with its reason, and
// wifi_mode_wanted() names the mode the drivers need now (a scan end returns to it).  Built only on boards with the
// feature `wifi`.  Net task only.

#include "net/internal/state.h"

#include <WiFi.h>

#include "core/log.h"
#include "net_text.h"
#include "net/product_net.h"

namespace net::internal
{

// No change = true without a call or a log line; else WiFi.mode() and one line with the reason.
bool wifi_mode_set(wifi_mode_t mode, const char *reason)
{
  const wifi_mode_t from = WiFi.getMode();
  if (from == mode)
  {
    return true;
  }
  if (!WiFi.mode(mode))
  {
    LOGE(kTag, "Wi-Fi mode %s failed (%s)", net_text::wifi_mode_name(static_cast<uint8_t>(mode)), reason);
    return false;
  }
  LOGI(kTag, "Wi-Fi mode %s -> %s (%s)", net_text::wifi_mode_name(static_cast<uint8_t>(from)),
       net_text::wifi_mode_name(static_cast<uint8_t>(mode)), reason);
  return true;
}

// AP on (or starting): AP+STA beside a started station with a network (the trial's overlay included), else AP alone;
// AP off: STA while the station is started, else the product's unused mode.
wifi_mode_t wifi_mode_wanted()
{
  if (s_ctx.ap_on || s_ctx.ap_starting)
  {
    return s_up.sta_started && s_ctx.cfg.wifi_ssid[0] != '\0' ? WIFI_AP_STA : WIFI_AP;
  }
  return s_up.sta_started ? WIFI_STA : kWifiModeUnused;
}

} // namespace net::internal
