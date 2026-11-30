// Wi-Fi transmit power limit of the net module (contract section 28, since 0.37.0): the product asks for a limit
// (net::set_tx_power(), any task); the net task decides the limit for the radio (lib/net/net_wifi_tx, the baseline
// while the configuration AP runs) and calls the driver only when it changes or the interface restarted.  While the
// request was always 0 the driver is never called, so a product that never sets a limit keeps the radio's own power.
// Without the feature `wifi` there is no radio: nothing is stored and nothing happens.

#include "net/net.h"
#include "net/internal/state.h"

#include <WiFi.h>
#include <esp_wifi.h>

#include <atomic>

#include "bsp/board.h"
#include "core/log.h"
#include "net_wifi_tx.h"

namespace net
{

namespace internal
{

namespace
{

// Limit requested by the product [0.25 dBm], 0 = none.  Written by any task, read by the net task; a module static
// (internal SRAM), only load/store.
std::atomic<int8_t> s_tx_request{net_tx::kAuto};

// Limit in effect and the pending re-apply after a restart.  Net task only.
net_tx::TxTracker s_tx;
// Power of the radio read before the first driver call [0.25 dBm], 0 = not read yet.  Net task only.
int8_t s_baseline = 0;

// Reads the radio's power once, before the first driver call (net task).  Leaves 0 when the read fails.
void read_baseline()
{
  if (s_baseline != 0)
  {
    return;
  }
  int8_t power = 0;
  const esp_err_t err = esp_wifi_get_max_tx_power(&power);
  if (err != ESP_OK)
  {
    LOGE(kTag, "Wi-Fi TX limit: reading the power failed: %s", esp_err_to_name(err));
    return;
  }
  s_baseline = power;
}

// Calls the driver for `want` and logs the change once with the read-back (the driver quantizes) (net task).
void apply(int8_t want)
{
  const esp_err_t err = esp_wifi_set_max_tx_power(want);
  if (err != ESP_OK)
  {
    if (s_tx.on_failed(want))
    {
      LOGE(kTag, "Wi-Fi TX limit %d.%02d dBm failed: %s", want / 4, (want % 4) * 25, esp_err_to_name(err));
    }
    return;
  }
  if (s_tx.on_applied(want))
  {
    const int now = static_cast<int>(WiFi.getTxPower());
    LOGI(kTag, "Wi-Fi TX limit: wanted %d.%02d dBm, in effect %d.%02d dBm", want / 4, (want % 4) * 25, now / 4,
         (now % 4) * 25);
  }
}

// Body of tx_power_step() while Wi-Fi runs (net task).
void apply_wanted_limit(bool interface_restarted)
{
  if (interface_restarted)
  {
    s_tx.on_interface_restart();
  }
  const int8_t request = s_tx_request.load();
  if (request != net_tx::kAuto)
  {
    read_baseline();
  }
  const int8_t want = net_tx::wanted(request, s_ctx.ap_on, s_baseline);
  if (s_tx.needs_apply(want))
  {
    apply(want);
  }
}

} // namespace

// One pass of the net task after power_save_step(): applies the wanted limit on change or after an interface restart
// (`interface_restarted`, the power save detection), only while the station or the AP is started.  Nothing on a board
// without the feature `wifi`.
void tx_power_step(bool interface_restarted)
{
  if constexpr (board::kFeatures.wifi)
  {
    if (s_up.sta_started || s_ctx.ap_on)
    {
      apply_wanted_limit(interface_restarted);
    }
    else if (interface_restarted)
    {
      s_tx.on_interface_restart();
    }
  }
}

} // namespace internal

// Stores the product's limit request; the net task applies it.  Any task.  Values outside the driver range are
// ignored; without the Wi-Fi feature nothing reads the request: not stored.
void set_tx_power(int8_t qdbm)
{
  if constexpr (board::kFeatures.wifi)
  {
    if (net_tx::valid_request(qdbm))
    {
      internal::s_tx_request.store(qdbm);
    }
  }
}

} // namespace net
