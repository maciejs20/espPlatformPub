// Wi-Fi setup wizard trial in the net task (since 0.31.0, op. 2026-11-20, docs/contract.md section 26): another task
// posts new station credentials (wifi_trial_start), the net task connects with them and DHCP while the configuration
// AP stays on, follows the station events through wifi_trial::Trial (lib/net/net_wifi_trial), hands working credentials
// to the product (Saving) and restarts once they are stored; a failure returns to the stored settings.  The request,
// the snapshot and the credentials of Saving live under s_mutex; the Trial and the active credentials belong to the
// net task.  Built on every board: without Wi-Fi a trial is never offered, and every station call sits under
// `if constexpr (board::kFeatures.wifi)` so such a board links no Wi-Fi driver (0.37.2; check_wifi_link.py checks the
// ELF).

#include "net/net.h"
#include "copy_bounded.h"
#include "net/internal/state.h"
#include "net/internal/addr_text.h"

#include <WiFi.h>

#include <atomic>
#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"

namespace net
{

namespace
{

constexpr size_t kSsidBytes = sizeof(WifiTrialStatus::ssid);
constexpr size_t kPassBytes = 65; // wifi_trial_credentials(): WPA2 passphrase or 64 hex digits, with the terminator
static_assert(sizeof(settings::Settings::wifi_ssid) >= kSsidBytes, "wifi_ssid shorter than an SSID");
static_assert(sizeof(settings::Settings::wifi_pass) >= kPassBytes, "wifi_pass shorter than a passphrase");
constexpr TickType_t kLockWait = pdMS_TO_TICKS(50);
// ip_mode value of DHCP (the settings contract, section 5): the trial and the stored result always use DHCP.
constexpr const char *kIpModeDhcp = "dhcp";

// Shared with other tasks, under internal::s_mutex.
struct Shared
{
  bool start_req = false;
  char req_ssid[kSsidBytes] = {};
  char req_pass[kPassBytes] = {};
  bool creds_ready = false; // Saving: the credentials below wait for the product
  char save_ssid[kSsidBytes] = {};
  char save_pass[kPassBytes] = {};
  WifiTrialStatus snap;
};
Shared s_shared;

// Net task only.
wifi_trial::Trial s_trial;
char s_ssid[kSsidBytes] = {};
char s_pass[kPassBytes] = {};
bool s_associated = false;
uint32_t s_disc_seen = 0;
// The AP map was asked for the target of this trial (once per trial) and the mapped BSSID (text, "" none).
bool s_map_tried = false;
char s_map_bssid[18] = {};
uint8_t s_map_channel = 0;
// Requests without the lock (any task sets, the net task takes with exchange; SRAM statics): the page read the result,
// the product's store result (stored_ok written before stored_req).
std::atomic<bool> s_seen_req{false};
std::atomic<bool> s_stored_req{false};
std::atomic<bool> s_stored_ok{false};
// Station disconnects (Arduino event task): count and the last reason; the net task reads both.  Two events between
// two net task passes are both counted with the last reason (a pass runs every cfg::kNetTaskPeriodMs).
std::atomic<uint32_t> s_disc_events{0};
std::atomic<uint16_t> s_disc_reason{0};

// True for the states in which the trial owns the station.
bool active_state(wifi_trial::State s)
{
  return s == wifi_trial::State::Connecting || s == wifi_trial::State::Saving || s == wifi_trial::State::Restarting;
}

// Zeroes a credential buffer.
template <size_t N> void wipe(char (&buf)[N])
{
  std::memset(buf, 0, N);
}

// Station disconnect event (Arduino event task): only counts it with its reason (project rules).
void on_disconnected(arduino_event_id_t, arduino_event_info_t info)
{
  s_disc_reason.store(info.wifi_sta_disconnected.reason);
  s_disc_events.fetch_add(1);
}

} // namespace

namespace internal
{

namespace
{

// Reconnects with the settings in effect (the trial's while it is active, else the stored ones).  Net task.
void reconnect_station(uint32_t now)
{
  if (s_up.sta_started)
  {
    apply_settings(now);
  }
  else
  {
    load_settings();
  }
}

// Takes the posted start out of the shared block (credentials copied, the shared copy zeroed).  Net task.
bool take_requests(Shared &out)
{
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  out.start_req = s_shared.start_req;
  if (s_shared.start_req)
  {
    std::memcpy(out.req_ssid, s_shared.req_ssid, kSsidBytes);
    std::memcpy(out.req_pass, s_shared.req_pass, kPassBytes);
    wipe(s_shared.req_pass);
  }
  s_shared.start_req = false;
  return true;
}

// The product took the credentials of Saving: the shared copy is zeroed (a busy lock leaves it to the next store,
// it is never handed out outside Saving).  Net task.
void forget_saved_credentials()
{
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (lock.locked())
  {
    s_shared.creds_ready = false;
    wipe(s_shared.save_pass);
  }
}

// Starts the trial of the posted credentials.  Net task.
void start_trial(uint32_t now, Shared &req)
{
  if (!s_trial.start(now, wifi_trial::deadline_ms(cfg::kWifiConnectTimeoutMs, cfg::kWifiScanMsPerChannel)))
  {
    return;
  }
  std::memcpy(s_ssid, req.req_ssid, kSsidBytes);
  std::memcpy(s_pass, req.req_pass, kPassBytes);
  s_associated = false;
  s_map_tried = false;
  s_map_bssid[0] = '\0';
  s_map_channel = 0;
  s_disc_seen = s_disc_events.load();
  LOGI(kTag, "Wi-Fi setup: trying '%s'", s_ssid);
  reconnect_station(now);
}

// Feeds the station events of this pass into the trial.  Net task.
void feed_events(uint32_t now, bool connected)
{
  const uint32_t events = s_disc_events.load();
  uint32_t fresh = events - s_disc_seen;
  s_disc_seen = events;
  const uint16_t reason = s_disc_reason.load();
  for (; fresh > 0 && s_trial.state() == wifi_trial::State::Connecting; --fresh)
  {
    s_trial.disconnected(reason, now);
  }
  bool assoc = false;
  if constexpr (board::kFeatures.wifi)
  {
    assoc = WiFi.STA.connected();
  }
  if (assoc && !s_associated)
  {
    s_trial.associated(now);
  }
  s_associated = assoc;
  if (connected && s_trial.state() == wifi_trial::State::Connecting)
  {
    s_trial.got_ip(now);
  }
}

// The access point of the snapshot: the mapped target, else the one the station is associated with.  Net task.
void fill_target(WifiTrialStatus &st)
{
  if (s_map_bssid[0] != '\0')
  {
    core_text::copy_bounded(st.bssid, s_map_bssid, sizeof st.bssid - 1);
    st.channel = s_map_channel;
    return;
  }
  if constexpr (board::kFeatures.wifi)
  {
    if (s_associated && active_state(s_trial.state()))
    {
      mac_text(WiFi.BSSID(), st.bssid, sizeof st.bssid);
      st.channel = static_cast<uint8_t>(WiFi.channel());
    }
  }
}

// Publishes the snapshot and, on entering Saving, the credentials for the product.  Net task.
void publish(uint32_t now, bool entered_saving)
{
  WifiTrialStatus st;
  st.read = true;
  st.state = s_trial.state();
  st.reason = s_trial.reason();
  core_text::copy_bounded(st.ssid, s_ssid, sizeof st.ssid - 1);
  if constexpr (board::kFeatures.wifi)
  {
    if (st.state == wifi_trial::State::Saving || st.state == wifi_trial::State::Restarting)
    {
      ip_text(WiFi.localIP(), st.ip, sizeof st.ip);
    }
  }
  st.restart_in_s = s_trial.restart_in_s(now);
  st.stage = s_trial.stage();
  st.remaining_ms = s_trial.remaining_ms(now);
  st.restart_in_ms = st.stage == wifi_trial::Stage::Restart ? st.remaining_ms : 0;
  fill_target(st);
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return;
  }
  if (entered_saving)
  {
    std::memcpy(s_shared.save_ssid, s_ssid, kSsidBytes);
    std::memcpy(s_shared.save_pass, s_pass, kPassBytes);
    s_shared.creds_ready = true;
  }
  // a start posted but not yet taken keeps its "connecting" snapshot
  if (!s_shared.start_req)
  {
    s_shared.snap = st;
  }
}

// Logs a state change of the trial.  Net task.
void log_change(wifi_trial::State before, wifi_trial::State now_state)
{
  if (before == now_state)
  {
    return;
  }
  char ip[16] = {};
  switch (now_state)
  {
  case wifi_trial::State::Saving:
    if constexpr (board::kFeatures.wifi)
    {
      ip_text(WiFi.localIP(), ip, sizeof ip);
    }
    LOGI(kTag, "Wi-Fi setup: connected, %s", ip);
    break;
  case wifi_trial::State::Failed:
    LOGW(kTag, "Wi-Fi setup: failed: %s", wifi_trial::reason_name(s_trial.reason()));
    break;
  default:
    break;
  }
}

} // namespace

// Registers the disconnect event of the trial (once, from the station driver's init).
void trial_init()
{
  if constexpr (board::kFeatures.wifi)
  {
    WiFi.onEvent(on_disconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
}

// See state.h: the strongest mapped access point of the trial's SSID, asked once per trial while Connecting.
bool trial_map_target(uint8_t (&bssid)[6], uint8_t &channel)
{
  if (s_trial.state() != wifi_trial::State::Connecting || s_map_tried)
  {
    return false;
  }
  s_map_tried = true;
  // the AP map exists only on boards with Wi-Fi (link/wifi_ap_map.cpp)
  if constexpr (board::kFeatures.wifi)
  {
    int8_t rssi = 0;
    uint16_t aps = 0;
    if (ap_map_pick(s_ssid, s_pass[0] != '\0', bssid, channel, rssi, aps))
    {
      s_trial.map_attempt();
      mac_text(bssid, s_map_bssid, sizeof s_map_bssid);
      s_map_channel = channel;
      LOGI(kTag, "Wi-Fi setup: '%s' from the AP map: AP %s, ch %u, %d dBm (%u APs)", s_ssid, s_map_bssid,
           static_cast<unsigned>(channel), static_cast<int>(rssi), static_cast<unsigned>(aps));
      return true;
    }
  }
  LOGI(kTag, "Wi-Fi setup: '%s' not in the AP map, connecting by name", s_ssid);
  return false;
}

// True while the trial owns the station.  Net task.
bool trial_active()
{
  return active_state(s_trial.state());
}

// The trial's credentials and DHCP over the settings copy while it is active.  Net task.
void trial_overlay(settings::Settings &cfg)
{
  if (!trial_active())
  {
    return;
  }
  core_text::copy_bounded(cfg.wifi_ssid, s_ssid, sizeof cfg.wifi_ssid - 1);
  core_text::copy_bounded(cfg.wifi_pass, s_pass, sizeof cfg.wifi_pass - 1);
  core_text::copy_bounded(cfg.ip_mode, kIpModeDhcp, sizeof cfg.ip_mode - 1);
}

// A reconnect scan of the trial's network ended without it.  Net task.
void trial_scan_missed(uint32_t now)
{
  s_trial.scan_missed(now);
}

// One pass: the posted requests, the station events, the timeouts, a drop or the restart, the snapshot.  Net task,
// boards with Wi-Fi.
void trial_step(uint32_t now, bool connected)
{
  const wifi_trial::State before = s_trial.state();
  Shared req;
  if (take_requests(req) && req.start_req)
  {
    start_trial(now, req);
    wipe(req.req_pass);
  }
  if (s_seen_req.exchange(false))
  {
    s_trial.seen(now);
  }
  if (s_stored_req.exchange(false))
  {
    forget_saved_credentials();
    s_trial.stored(s_stored_ok.load(), now);
    if (s_trial.state() == wifi_trial::State::Restarting)
    {
      LOGI(kTag, "Wi-Fi setup: settings stored, restart in %lu s",
           static_cast<unsigned long>(s_trial.restart_in_s(now)));
    }
    else
    {
      LOGW(kTag, "Wi-Fi setup: settings not stored");
    }
  }
  if (trial_active())
  {
    feed_events(now, connected);
  }
  const wifi_trial::Action a = s_trial.step(now);
  log_change(before, s_trial.state());
  publish(now, before != wifi_trial::State::Saving && s_trial.state() == wifi_trial::State::Saving);
  if (a.connect_by_name)
  {
    LOGI(kTag, "Wi-Fi setup: mapped AP not found, connecting by name");
    reconnect_station(now);
  }
  if (a.drop_trial)
  {
    wipe(s_pass);
    reconnect_station(now);
  }
  if (a.restart)
  {
    supervisor::restart_now(supervisor::RestartReason::WifiSetup);
  }
}

} // namespace internal

// See net.h.
TrialStart wifi_trial_start(const char *ssid, const char *pass)
{
  if constexpr (!board::kNetOffer.wifi)
  {
    return TrialStart::NotOffered;
  }
  {
    rtos::MutexLock lock(internal::s_mutex, kLockWait);
    if (!lock.locked() || s_shared.start_req || active_state(s_shared.snap.state))
    {
      return TrialStart::Busy;
    }
    const Status &st = internal::s_status;
    if (st.uplink_up || (st.uplink != Link::None && st.uplink != Link::WifiSta))
    {
      return TrialStart::NotOffered;
    }
    core_text::copy_bounded(s_shared.req_ssid, ssid, kSsidBytes - 1);
    core_text::copy_bounded(s_shared.req_pass, pass, kPassBytes - 1);
    s_shared.start_req = true;
    s_shared.snap = WifiTrialStatus{};
    s_shared.snap.read = true;
    s_shared.snap.state = wifi_trial::State::Connecting;
    core_text::copy_bounded(s_shared.snap.ssid, ssid, kSsidBytes - 1);
  }
  internal::wake_net_task();
  return TrialStart::Started;
}

// See net.h.
WifiTrialStatus wifi_trial()
{
  rtos::MutexLock lock(internal::s_mutex, kLockWait);
  if (!lock.locked())
  {
    return WifiTrialStatus{};
  }
  WifiTrialStatus st = s_shared.snap;
  st.read = true;
  return st;
}

// See net.h.
void wifi_trial_seen()
{
  s_seen_req.store(true);
}

// See net.h.
bool wifi_trial_credentials(char (&ssid)[33], char (&pass)[65])
{
  rtos::MutexLock lock(internal::s_mutex, kLockWait);
  if (!lock.locked() || !s_shared.creds_ready || s_shared.snap.state != wifi_trial::State::Saving)
  {
    return false;
  }
  std::memcpy(ssid, s_shared.save_ssid, sizeof ssid);
  std::memcpy(pass, s_shared.save_pass, sizeof pass);
  return true;
}

// See net.h.
void wifi_trial_stored(bool ok)
{
  s_stored_ok.store(ok);
  s_stored_req.store(true);
  internal::wake_net_task();
}

} // namespace net
