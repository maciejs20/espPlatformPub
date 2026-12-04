// Definitions of the net task state declared in net/internal/state.h (net module only).

#include "net/internal/state.h"

#include "app/app_config.h"

namespace net::internal
{

SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
Status s_status;

std::atomic<bool> s_reconnect{false};
std::atomic<bool> s_ip_change{false};
std::atomic<bool> s_time_config{false};
std::atomic<bool> s_portal_config{false};
std::atomic<bool> s_auth_changed{false};
std::atomic<bool> s_network_saved{false};
std::atomic<bool> s_time_synced{false};
std::atomic<uint8_t> s_time_source{static_cast<uint8_t>(TimeSource::None)};
std::atomic<bool> s_rtc_store{false};
std::atomic<bool> s_time_sync_req{false};
std::atomic<uint32_t> s_last_sync_epoch{0};
std::atomic<uint32_t> s_sta_connect_events{0};
std::atomic<bool> s_shutdown_req{false};
std::atomic<bool> s_scan_req{false};
std::atomic<bool> s_ap_req{false};

ScanResult s_scan;
bool s_scan_have_result = false;
uint32_t s_scan_done_ms = 0;
ApRow *s_ap_rows = nullptr;
size_t s_ap_rows_n = 0;
uint32_t s_ap_rows_ms = 0;
bool s_ap_rows_have = false;
SemaphoreHandle_t s_shutdown_done = nullptr;
StaticSemaphore_t s_shutdown_done_buf;
TaskHandle_t s_task = nullptr;
net_uplink::Uplink s_boot_uplink = net_uplink::Uplink::Wifi;
net_uplink::ApMode s_boot_ap = net_uplink::ApMode::Fallback;
std::atomic<bool> s_service_mode{false};
uint16_t s_phy_regs[kPhyRegCount] = {};
bool s_phy_ok = false;
std::atomic<uint32_t> s_phy_req_asked{0};
std::atomic<uint32_t> s_phy_req_done{0};
std::atomic<bool> s_phycfg_req{false};
uint8_t s_phycfg = 0;
bool s_phycfg_ok = false;
Ctx s_ctx;

namespace
{

// Times of the uplink rules from the firmware configuration.
net_uplink::Timing uplink_timing()
{
  net_uplink::Timing t;
  t.auto_eth_wait_ms = cfg::kNetAutoEthWaitMs;
  t.ap_fallback_ms = cfg::kWifiApFallbackMs;
  t.ap_grace_ms = cfg::kApShutdownGraceMs;
  t.service_eth_wait_ms = cfg::kServiceModeEthWaitMs;
  return t;
}

} // namespace

net_uplink::Planner s_planner(uplink_timing());
UplinkCtx s_up;

// Notifies the net task once; see state.h. s_task is written once by start() before any poster runs.
bool wake_net_task()
{
  if (s_task == nullptr)
  {
    return false;
  }
  xTaskNotifyGive(s_task);
  return true;
}

} // namespace net::internal
