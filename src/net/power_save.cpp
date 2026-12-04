// Wi-Fi modem sleep of the net module: the power manager asks for it while the screen is off
// (net::set_power_save(), any task), and automatic light sleep needs it while on (cpu_clock::light_sleep(), since
// 0.62.0); the net task decides the mode (lib/net/net_wifi_ps, never while the
// configuration AP runs) and calls the driver only when the mode changes or the interface restarted.  Without the
// feature `wifi` there is no radio: the request is stored and nothing else happens.

#include "net/net.h"
#include "net/internal/state.h"

#include <WiFi.h>
#include <esp_wifi.h>

#include <atomic>

#include "bsp/board.h"
#include "core/cpu_clock.h"
#include "core/log.h"
#include "net_text.h"
#include "net_wifi_ps.h"

namespace net
{

namespace internal
{

namespace
{

// Power save wanted by the power manager.  Written by any task, read by the net task; a module static
// (internal SRAM), only load/store.
std::atomic<bool> s_power_save_wanted{false};

// Mode in effect on the radio and the pending re-apply after a restart.  Net task only.
power::WifiPsTracker s_ps;
// Interface state seen in the previous pass: a change of the Wi-Fi mode or a new station connection
// means the interface (re)started.  Net task only.
wifi_mode_t s_last_mode = WIFI_MODE_NULL;
bool s_last_connected = false;

// IDF type of a power save mode.
wifi_ps_type_t idf_ps_type(power::WifiPsMode m)
{
  return m == power::WifiPsMode::MinModem ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE;
}

// Puts mode `m` on the radio (net task).  Arduino keeps the value and applies it itself when the station
// interface starts; a started station gets it now.  Returns the driver result (ESP_OK when the station is
// not started yet: the value is stored for its start).
esp_err_t set_radio_ps(power::WifiPsMode m)
{
  const wifi_ps_type_t type = idf_ps_type(m);
  // The result is not used: setSleep() also returns false when its stored value is already `type`.
  WiFi.setSleep(type);
  if (!WiFi.STA.started())
  {
    return ESP_OK;
  }
  return esp_wifi_set_ps(type);
}

// Applies the wanted power save when it is not in effect (net task).
void apply_if_needed()
{
  const bool sleep = power::modem_sleep_wanted(s_power_save_wanted.load(), cpu_clock::light_sleep());
  const power::WifiPsMode wanted = power::wifi_ps_mode(sleep, s_ctx.ap_on);
  if (!s_ps.needs_apply(wanted))
  {
    return;
  }
  const esp_err_t err = set_radio_ps(wanted);
  const bool on = wanted == power::WifiPsMode::MinModem;
  if (err == ESP_OK)
  {
    if (s_ps.on_applied(wanted))
    {
      LOGI(kTag, "Wi-Fi power save %s", on ? "on" : "off");
    }
  }
  else if (s_ps.on_failed(wanted))
  {
    LOGE(kTag, "Wi-Fi power save %s failed: %s", on ? "on" : "off", esp_err_to_name(err));
  }
}

// Body of power_save_step() on a board with Wi-Fi (net task): after an interface restart the mode is applied again
// and the power save in effect is logged with the Wi-Fi mode (since 0.32.0).  Returns true when the interface
// restarted in this pass (the transmit power limit uses the same detection, tx_power.cpp).
bool apply_wanted_mode()
{
  const wifi_mode_t mode = WiFi.getMode();
  const bool connected = WiFi.status() == WL_CONNECTED;
  // A restarted or reconnected interface may have lost the mode: apply it again.
  const bool restarted = mode != s_last_mode || (connected && !s_last_connected);
  if (restarted)
  {
    s_ps.on_interface_restart();
  }
  s_last_mode = mode;
  s_last_connected = connected;
  apply_if_needed();
  if (restarted)
  {
    wifi_ps_type_t ps = WIFI_PS_NONE;
    const char *ps_text = esp_wifi_get_ps(&ps) == ESP_OK ? net_text::ps_name(static_cast<uint8_t>(ps)) : "?";
    const char *mode_text = net_text::wifi_mode_name(static_cast<uint8_t>(mode));
    LOGI(kTag, "Wi-Fi interface restart (mode %s): power save %s", mode_text, ps_text);
  }
  return restarted;
}

} // namespace

// Start-up of the net task, before the first WiFi.mode(): the radio starts without power save (Arduino's
// own default is modem sleep, so the stored value is set explicitly).
void power_save_start()
{
  if constexpr (board::kFeatures.wifi)
  {
    s_last_mode = WiFi.getMode();
    s_ps.on_interface_restart();
    power_save_step();
  }
}

// One pass of the net task after step(): detects an interface restart, computes the wanted mode from the
// request and the AP state and calls the driver only when needed; a change and a failure are logged once.  Nothing
// on a board without the feature `wifi`.  Returns true when the Wi-Fi interface restarted in this pass.
bool power_save_step()
{
  if constexpr (board::kFeatures.wifi)
  {
    return apply_wanted_mode();
  }
  return false;
}

// True when modem sleep is in effect on the radio (last successful call).  Net task only.
bool power_save_applied()
{
  return s_ps.applied() == power::WifiPsMode::MinModem;
}

} // namespace internal

// Stores the power save request of the power manager; the net task applies it.  Any task.  Without the Wi-Fi
// feature there is no radio and nothing reads the request: not stored (Z-798).
void set_power_save(bool on)
{
  if constexpr (board::kFeatures.wifi)
  {
    internal::s_power_save_wanted.store(on);
  }
}

} // namespace net
