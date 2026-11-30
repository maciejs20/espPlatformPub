// Time of the net module: time zone rule and NTP server from the settings (SNTP started once and left running), the
// one-time log of the first synchronisation and the write of each sync to the board RTC (feature `rtc`). Net task;
// the SNTP callback only sets flags.

#include "net/internal/state.h"

#include <Arduino.h>

#include <esp_sntp.h>

#include <ctime>

#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/log.h"
#include "time_zones.h"

namespace net::internal
{

// SNTP callback: only flags the synchronisation and keeps its time (the net task logs it and writes the board RTC).
void on_time_sync(struct timeval *tv)
{
  s_last_sync_epoch.store(core_clock::api_epoch(tv != nullptr ? static_cast<int64_t>(tv->tv_sec) : 0));
  s_time_synced.store(true);
  s_time_source.store(static_cast<uint8_t>(TimeSource::Ntp));
  s_rtc_store.store(true);
}

// Writes an SNTP sync to the board RTC once per sync (the flag of on_time_sync); nothing without the `rtc` feature.
void rtc_store_step()
{
  if constexpr (board::kFeatures.rtc)
  {
    if (s_rtc_store.exchange(false))
    {
      bsp::rtc_store_now();
    }
  }
}

// SNTP retries on its own and keeps working across link drops; restarting it
// on every connect would reset its state, and with frequent drops the time
// would never synchronise.
void time_apply()
{
  // validate() keeps the range, so a rule always exists; the default zone as a fallback.
  const char *rule = time_zones::rule(s_ctx.cfg.time_zone);
  if (rule == nullptr)
  {
    rule = time_zones::rule(time_zones::kDefault);
  }
  configTzTime(rule, s_ctx.cfg.ntp_server);
  s_ctx.time_started = true;
  LOGI(kTag, "time: zone %lu '%s', NTP %s", static_cast<unsigned long>(s_ctx.cfg.time_zone), rule,
       s_ctx.cfg.ntp_server);
}

// Serves a "sync now" request: restarts the running SNTP client (it sends a request at once and calls on_time_sync()
// on the answer), or starts it with the settings when no uplink came up since boot.  sntp_restart() takes the lwIP
// core lock itself.
void time_sync_step()
{
  if (!s_time_sync_req.exchange(false))
  {
    return;
  }
  if (core_clock::sync_step(s_ctx.time_started) == core_clock::SyncStep::Start)
  {
    time_apply();
    return;
  }
  const bool restarted = esp_sntp_restart();
  LOGI(kTag, "time: sync requested, SNTP %s", restarted ? "restarted" : "not running");
}

// Logs the first time synchronisation with the local time, once.
void log_time_sync()
{
  if (s_ctx.time_sync_logged || !s_time_synced.load())
  {
    return;
  }
  s_ctx.time_sync_logged = true;
  char t[24];
  if (local_time(t, sizeof(t), "%Y-%m-%d %H:%M:%S"))
  {
    LOGI(kTag, "time synchronized: %s", t);
  }
}

} // namespace net::internal
