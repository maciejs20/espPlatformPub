// Wi-Fi scan state of the net module for the settings page: the end of a scan and the publication of the deduplicated
// list (lib/net/wifi_scan_list) for the web API under a mutex.  Built on every board: a board without a station
// publishes a failed scan at once.  Starting and polling a scan are in link/wifi_scan.cpp (feature `wifi`).  Net task;
// the list is read through the snapshot.  A publication refused by a busy lock is kept and retried (NS-3).

#include "net/internal/state.h"

#include <algorithm>
#include <cstring>

#include <esp_heap_caps.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "wifi_scan_list.h"

namespace net::internal
{

namespace
{

// Publication a busy lock refused (NS-3), retried by scan_publish_retry(); its list storage (PSRAM,
// cfg::kWifiScanMaxNetworks entries, about 700 B) is allocated on the first refusal with a list and kept.  Net task
// only.
wifiscan::PendingPublish s_pending;
wifiscan::Network *s_pending_list = nullptr;

// Keeps a refused publication for the next pass (the latest wins).  Net task.
void keep_pending(bool scanning, bool failed, const wifiscan::Network *list, size_t count, uint32_t now)
{
  if (list != nullptr && s_pending_list == nullptr && cfg::kWifiScanMaxNetworks > 0)
  {
    s_pending_list = static_cast<wifiscan::Network *>(
        heap_caps_malloc(sizeof(wifiscan::Network) * cfg::kWifiScanMaxNetworks, psram::kCaps));
    s_pending.attach(s_pending_list, s_pending_list != nullptr ? cfg::kWifiScanMaxNetworks : 0);
  }
  if (!s_pending.set(scanning, failed, list, count, now))
  {
    LOGW(kTag, "Wi-Fi scan result lost: lock busy, no memory to keep it");
  }
}

} // namespace

// Publishes the scan state and, with a result, the network list under the mutex; a busy lock keeps this publication
// for scan_publish_retry() (NS-3).  Net task.
void scan_publish(bool scanning, bool failed, const wifiscan::Network *list, size_t count, uint32_t now)
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    keep_pending(scanning, failed, list, count, now);
    return;
  }
  s_scan.scanning = scanning;
  s_scan.failed = failed;
  // A board without Wi-Fi has no scan list (and no scanner that hands one over).
  if constexpr (cfg::kWifiScanMaxNetworks > 0)
  {
    if (list != nullptr)
    {
      std::copy(list, list + count, s_scan.networks.data());
      s_scan.count = count;
      s_scan_have_result = true;
      s_scan_done_ms = now;
    }
  }
}

// Publishes a kept publication again with its own time; a still busy lock keeps it once more.  Net task.
void scan_publish_retry()
{
  wifiscan::Publication p;
  if (s_pending.take(p))
  {
    scan_publish(p.scanning, p.failed, p.has_list ? p.list : nullptr, p.count, p.at);
  }
}

// Marks the scan as ended at `now` (start of the minimum interval).
void scan_end(uint32_t now)
{
  s_ctx.scan_running = false;
  s_ctx.scan_ended = true;
  s_ctx.scan_end_ms = now;
}

} // namespace net::internal
