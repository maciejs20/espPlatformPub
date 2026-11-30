// Wi-Fi scans of the net module: the radio scan shared by the settings page scan and the reconnect / roam scans of
// wifi_roam.cpp (one at a time, ESP-IDF directly so the dwell and home channel times are set, since 0.9.8), and the
// settings page scan itself: start on request (rate-limited, interrupts a pending connection attempt) and poll for the
// result, which scan.cpp publishes.  Built only on boards with the feature `wifi` (scripts/build/features.py), so a
// board without Wi-Fi links no Wi-Fi code.  Net task only; the scan-done event callback only sets an atomic.

#include "net/internal/state.h"

#include <WiFi.h>
#include <esp_wifi.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "net_text.h"
#include "net_wifi_roam.h"
#include "wifi_scan_list.h"

// ESP-IDF limits of the scan times (esp_wifi.h, esp_wifi_scan_start and esp_wifi_set_scan_parameters): the home
// channel time 30-150 ms; a dwell above 1500 ms may disconnect the station.
static_assert(cfg::kWifiScanHomeDwellMs >= 30 && cfg::kWifiScanHomeDwellMs <= 150, "home channel time out of range");
static_assert(cfg::kWifiScanMsPerChannel <= 1500, "scan dwell above the ESP-IDF limit");
static_assert(cfg::kWifiScanActiveMinMs <= cfg::kWifiScanMsPerChannel, "shortest dwell above the longest");

namespace net::internal
{

namespace
{

// Outcome of the last scan-done event: 0 none yet, 1 success, 2 failure (written by the Arduino event task, read and
// cleared by the net task; an SRAM static).
std::atomic<uint8_t> s_radio_done{0};
// The scan-done event is registered (net task, once).
bool s_done_registered = false;

// Scan-done event (Arduino event task): stores the outcome only.  Arduino's own handler ignores this scan
// (WiFiScan.cpp:120: no WIFI_SCANNING_BIT), so the records stay in the driver for the net task.
void on_scan_done(arduino_event_id_t, arduino_event_info_t info)
{
  s_radio_done.store(info.wifi_scan_done.status == 0 ? 1 : 2);
}

} // namespace

namespace
{

// Owner of the running radio scan (since 0.32.0): set by a successful start, cleared by radio_scan_end(); its start
// time and the records read.  Net task only.
bool s_owner_set = false;
net_text::ScanOwner s_owner = net_text::ScanOwner::Page;
uint32_t s_owner_ms = 0;
unsigned s_records = 0;

// Frees the records left in the driver; a driver without a list answers an error that changes nothing, so it is not
// logged.
void clear_records()
{
  (void)esp_wifi_clear_ap_list();
}

// Stops the driver's scan (a failure is logged) and frees its records; the done flag is cleared so a late event does
// not end the next scan.
void stop_scan()
{
  const esp_err_t err = esp_wifi_scan_stop();
  if (err != ESP_OK)
  {
    LOGW(kTag, "Wi-Fi scan stop failed: %s", esp_err_to_name(err));
  }
  clear_records();
  s_radio_done.store(0);
  s_ctx.radio_scan_on = false;
}

} // namespace

// Active scan of every channel: dwell cfg::kWifiScanActiveMinMs..kWifiScanMsPerChannel per channel (the shortest when
// the channel stays silent), cfg::kWifiScanHomeDwellMs back on the home channel between two channels while connected.
// Asynchronous: the net task never waits for it.  Hidden networks are reported only with `show_hidden` (the AP channel
// survey, since 0.29.0).  The station interface is added to the mode for the scan (radio_scan_end() releases it).
bool radio_scan_start(net_text::ScanOwner owner, const char *ssid, uint32_t now, bool show_hidden)
{
  if (!s_done_registered)
  {
    WiFi.onEvent(on_scan_done, ARDUINO_EVENT_WIFI_SCAN_DONE);
    s_done_registered = true;
  }
  const char *name = net_text::scan_owner_name(owner);
  char reason[24];
  snprintf(reason, sizeof reason, "scan %s", name);
  // As Arduino's scanNetworks(): the scan needs the station interface.
  wifi_mode_set(static_cast<wifi_mode_t>(WiFi.getMode() | WIFI_MODE_STA), reason);
  s_radio_done.store(0);
  wifi_scan_config_t sc = {};
  sc.ssid = reinterpret_cast<uint8_t *>(const_cast<char *>(ssid));
  sc.channel = 0;
  sc.show_hidden = show_hidden;
  sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  sc.scan_time.active.min = cfg::kWifiScanActiveMinMs;
  sc.scan_time.active.max = cfg::kWifiScanMsPerChannel;
  sc.home_chan_dwell_time = cfg::kWifiScanHomeDwellMs;
  const esp_err_t err = esp_wifi_scan_start(&sc, false);
  if (err != ESP_OK)
  {
    LOGW(kTag, "Wi-Fi scan start failed: %s", esp_err_to_name(err));
    wifi_mode_set(wifi_mode_wanted(), "scan start failed");
    return false;
  }
  LOGI(kTag, "radio scan %s start (%u ms per channel, home %u ms)", name,
       static_cast<unsigned>(cfg::kWifiScanMsPerChannel), static_cast<unsigned>(cfg::kWifiScanHomeDwellMs));
  s_owner_set = true;
  s_owner = owner;
  s_owner_ms = now;
  s_records = 0;
  s_ctx.radio_scan_on = true;
  s_ctx.radio_scan_ms = now;
  return true;
}

// Done on the event; a failure event or no event within the deadline (the driver is told to stop, the records freed)
// is Failed and ends the scan.
RadioScan radio_scan_poll(uint32_t now)
{
  const uint8_t done = s_radio_done.load();
  if (done == 1)
  {
    s_ctx.radio_scan_on = false;
    return RadioScan::Done;
  }
  if (done == 2 || now - s_ctx.radio_scan_ms >= wifi_roam::kScanDeadlineMs)
  {
    stop_scan();
    radio_scan_end("failed");
    return RadioScan::Failed;
  }
  return RadioScan::Running;
}

// One record at a time (esp_wifi_scan_get_ap_record frees it in the driver): no list buffer; counted for the end line.
bool radio_scan_next(wifi_ap_record_t &rec)
{
  if (esp_wifi_scan_get_ap_record(&rec) != ESP_OK)
  {
    return false;
  }
  ++s_records;
  return true;
}

// Frees what is left after a read and ends the scan as "ok".
void radio_scan_clear()
{
  clear_records();
  radio_scan_end("ok");
}

// Stop, then free, then end as "aborted"; no-op without a running scan.
void radio_scan_abort()
{
  if (!s_ctx.radio_scan_on)
  {
    return;
  }
  stop_scan();
  radio_scan_end("aborted");
}

// One end line with the owner, records and duration, then the mode the drivers want; no-op once the owner is cleared.
void radio_scan_end(const char *how)
{
  if (!s_owner_set)
  {
    return;
  }
  s_owner_set = false;
  LOGI(kTag, "radio scan %s end: %u APs, %lu ms, %s", net_text::scan_owner_name(s_owner), s_records,
       static_cast<unsigned long>(millis() - s_owner_ms), how);
  wifi_mode_set(wifi_mode_wanted(), "scan end");
}

// A running station connection attempt blocks the scan (ESP_ERR_WIFI_STATE): it is stopped; the next one follows
// after a full kWifiRetryPeriodMs (with reconnect by scan: the attempt times out and a reconnect scan follows).  Called
// before a scan of the settings page or of the AP channel survey (net task).
void radio_scan_free_station(uint32_t now)
{
  if (WiFi.status() != WL_CONNECTED && s_ctx.cfg.wifi_ssid[0] != '\0')
  {
    WiFi.disconnect(false, false);
    s_ctx.last_attempt_ms = now;
  }
}

namespace
{

// AP run whose "answered from the AP map" / "refused" line was logged (each once per AP run).  Net task only.
uint16_t s_map_line_run = UINT16_MAX;

// While the configuration AP runs no radio scan ever starts (op. 2026-11-20): with a valid map the state is published
// again (the map's list stays), without one the scan is published as failed (the page offers only a typed SSID).
void scan_answer_from_map(uint32_t now)
{
  const bool log_line = s_map_line_run != s_ctx.ap_run;
  s_map_line_run = s_ctx.ap_run;
  if (ap_map_valid())
  {
    scan_publish(false, false, nullptr, 0, now);
    if (log_line)
    {
      LOGI(kTag, "Wi-Fi scan answered from the AP map (%lu s old)",
           static_cast<unsigned long>(ap_map_age_ms(now) / 1000));
    }
    return;
  }
  scan_publish(false, true, nullptr, 0, now);
  if (log_line)
  {
    LOGW(kTag, "Wi-Fi scan refused: the configuration AP runs without an AP map");
  }
}

} // namespace

// Answers from the AP map while the configuration AP runs; else starts the settings page scan unless one runs or the
// last ended less than cfg::kWifiScanMinIntervalMs ago (then the state is published again); a reconnect or roam scan
// in progress postpones it to a later pass (the request stays); a failed start is published as failed.
void scan_start(uint32_t now)
{
  if (ap_map_answers())
  {
    scan_answer_from_map(now);
    return;
  }
  if (s_ctx.scan_running || (s_ctx.scan_ended && now - s_ctx.scan_end_ms < cfg::kWifiScanMinIntervalMs))
  {
    scan_publish(s_ctx.scan_running, false, nullptr, 0, now);
    return;
  }
  if (s_ctx.radio_scan_on)
  {
    s_scan_req.store(true);
    scan_publish(true, false, nullptr, 0, now);
    return;
  }
  radio_scan_free_station(now);
  if (!radio_scan_start(net_text::ScanOwner::Page, nullptr, now))
  {
    scan_end(now);
    scan_publish(false, true, nullptr, 0, now);
    return;
  }
  s_ctx.scan_running = true;
  scan_publish(true, false, nullptr, 0, now);
}

// Polls a running settings page scan: on completion builds the list (one entry per SSID, sorted) and the AP map, frees
// the scan records and publishes it; a failed scan is published as failed.
void scan_poll(uint32_t now)
{
  const RadioScan st = radio_scan_poll(now);
  if (st == RadioScan::Running)
  {
    return;
  }
  scan_end(now);
  if (st == RadioScan::Failed)
  {
    LOGW(kTag, "Wi-Fi scan failed");
    scan_publish(false, true, nullptr, 0, now);
    return;
  }
  wifiscan::Network list[cfg::kWifiScanMaxNetworks];
  size_t count = 0;
  unsigned found = 0;
  wifi_ap_record_t rec;
  ap_map_begin();
  while (radio_scan_next(rec))
  {
    ++found;
    ap_map_add(rec);
    const char *ssid = reinterpret_cast<const char *>(rec.ssid);
    wifiscan::add(list, count, cfg::kWifiScanMaxNetworks, ssid, strnlen(ssid, sizeof rec.ssid), rec.rssi,
                  rec.authmode != WIFI_AUTH_OPEN);
  }
  radio_scan_clear();
  ap_map_end(now);
  wifiscan::sort(list, count);
  scan_publish(false, false, list, count, now);
  LOGI(kTag, "Wi-Fi scan: %u access points, %u networks", found, static_cast<unsigned>(count));
}

} // namespace net::internal
