// AP client log of the net module (since 0.26.0, op. 2026-11-20): while the configuration AP runs, every client
// connect, address, leave or drop with its reason and wrong password reaches the log, repeated attempts collapsed by
// lib/net/net_ap_log.  Built only on boards with the feature `wifi` (scripts/build/features_base.py).
//
// Threads: on_ap_event() runs in the SDK's sys_evt task and only posts the event to a static queue (no log, lock or
// allocation); everything else runs in the net task, also the station list read for the clients' signal (0.27.0).

#include "net/internal/state.h"

#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstring>

#include "core/log.h"
#include "net_ap_log.h"

namespace net::internal
{

namespace
{

// Queue length: an attempt brings 2-3 events and the net task drains every cfg::kNetTaskPeriodMs (250 ms); 16 holds
// several clients trying at once.
constexpr UBaseType_t kQueueLen = 16;

// Queue between the event handler and the net task; internal SRAM (the handler may run while flash is busy).
StaticQueue_t s_q_buf;
uint8_t s_q_storage[kQueueLen * sizeof(ap_log::Event)];
QueueHandle_t s_q = nullptr;
// Events the handler could not post (queue full); written by sys_evt, read and reset by the net task.
std::atomic<uint32_t> s_lost{0};
// Net task only: the collapser, the loss count already logged in this AP run, and the registration state.
ap_log::Collapser s_coll;
// Net task only: the last signal of each client (since 0.27.0), refreshed from the AP's station list while draining.
ap_log::RssiTable s_rssi;
uint32_t s_lost_logged = 0;
bool s_registered = false;

// Copies a 6-byte MAC.
void copy_mac(uint8_t (&dst)[6], const uint8_t *src)
{
  std::memcpy(dst, src, sizeof dst);
}

// SDK event handler (sys_evt task): maps the event to ap_log::Event and posts it; counts a loss when the queue is full.
void on_ap_event(void *, esp_event_base_t base, int32_t id, void *data)
{
  if (data == nullptr || s_q == nullptr)
  {
    return;
  }
  ap_log::Event ev;
  if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED)
  {
    const auto *d = static_cast<const ip_event_ap_staipassigned_t *>(data);
    ev.kind = ap_log::Kind::IpAssigned;
    copy_mac(ev.mac, d->mac);
    ev.ip[0] = esp_ip4_addr1(&d->ip);
    ev.ip[1] = esp_ip4_addr2(&d->ip);
    ev.ip[2] = esp_ip4_addr3(&d->ip);
    ev.ip[3] = esp_ip4_addr4(&d->ip);
  }
  else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED)
  {
    const auto *d = static_cast<const wifi_event_ap_staconnected_t *>(data);
    ev.kind = ap_log::Kind::Connected;
    copy_mac(ev.mac, d->mac);
    ev.aid = d->aid;
  }
  else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED)
  {
    const auto *d = static_cast<const wifi_event_ap_stadisconnected_t *>(data);
    ev.kind = ap_log::Kind::Disconnected;
    copy_mac(ev.mac, d->mac);
    ev.aid = d->aid;
    ev.reason = d->reason;
  }
  else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_WRONG_PASSWORD)
  {
    const auto *d = static_cast<const wifi_event_ap_wrong_password_t *>(data);
    ev.kind = ap_log::Kind::WrongPassword;
    copy_mac(ev.mac, d->mac);
  }
  else
  {
    return;
  }
  if (xQueueSend(s_q, &ev, 0) != pdTRUE)
  {
    s_lost.fetch_add(1);
  }
}

// Registers the handler for one event; returns false (logged) on failure.
bool register_event(esp_event_base_t base, int32_t id)
{
  const esp_err_t err = esp_event_handler_instance_register(base, id, &on_ap_event, nullptr, nullptr);
  if (err != ESP_OK)
  {
    LOGW(kTag, "AP client log: event registration failed: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// Logs the lines: a failure as warning, the rest as info.
void emit(const ap_log::Lines &lines)
{
  for (uint8_t i = 0; i < lines.count; ++i)
  {
    char buf[ap_log::kLineCap];
    if (!ap_log::format_line(lines.items[i], buf, sizeof buf))
    {
      continue;
    }
    if (ap_log::is_warning(lines.items[i]))
    {
      LOGW(kTag, "%s", buf);
    }
    else
    {
      LOGI(kTag, "%s", buf);
    }
  }
}

// Stores the signal of every client the AP holds now (net task; esp_wifi_ap_get_sta_list copies the driver's list,
// never called from the event handler).  A failed read keeps the last values.
void refresh_rssi()
{
  wifi_sta_list_t list = {};
  if (esp_wifi_ap_get_sta_list(&list) != ESP_OK)
  {
    return;
  }
  for (int i = 0; i < list.num && i < ESP_WIFI_MAX_CONN_NUM; ++i)
  {
    s_rssi.put(list.sta[i].mac, list.sta[i].rssi);
  }
}

// Takes at most kQueueLen queued events into the collapser and logs its lines; events after the AP stopped are
// dropped.
void drain(uint32_t now)
{
  ap_log::Event ev;
  bool refreshed = false;
  for (UBaseType_t i = 0; i < kQueueLen && xQueueReceive(s_q, &ev, 0) == pdTRUE; ++i)
  {
    if (!s_ctx.ap_on)
    {
      continue;
    }
    // One list read per drain, only when there is an event: a connected client's current signal; a gone client is no
    // longer listed, so its line shows the last value read.
    if (!refreshed)
    {
      refresh_rssi();
      refreshed = true;
    }
    ev.rssi = s_rssi.get(ev.mac);
    emit(s_coll.on_event(ev, now));
  }
}

} // namespace

// Starts the AP client log for a new AP run (net task, from ap_start()); the first call creates the queue and
// registers the handlers, a failed registration leaves the log off.
void ap_log_start()
{
  if (s_q == nullptr)
  {
    s_q = xQueueCreateStatic(kQueueLen, sizeof(ap_log::Event), s_q_storage, &s_q_buf);
    s_registered = s_q != nullptr && register_event(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED) &&
                   register_event(WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED) &&
                   register_event(WIFI_EVENT, WIFI_EVENT_AP_WRONG_PASSWORD) &&
                   register_event(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED);
  }
  if (s_q == nullptr)
  {
    return;
  }
  xQueueReset(s_q);
  s_coll.flush();
  s_rssi.clear();
  s_lost.store(0);
  s_lost_logged = 0;
}

// Net task step: logs the summaries of ended windows, then the queued events; the loss line once per AP run.
void ap_log_step(uint32_t now)
{
  if (s_q == nullptr || !s_registered)
  {
    return;
  }
  emit(s_coll.on_tick(now));
  drain(now);
  const uint32_t lost = s_lost.load();
  if (lost > 0 && s_lost_logged == 0)
  {
    LOGW(kTag, "AP client events lost: %lu (queue full)", static_cast<unsigned long>(lost));
    s_lost_logged = lost;
  }
}

// Ends the AP run of the log (net task, from ap_stop() while the AP still counts as on): the queued events, every
// pending summary and the losses not yet logged.
void ap_log_stop(uint32_t now)
{
  if (s_q == nullptr || !s_registered)
  {
    return;
  }
  drain(now);
  emit(s_coll.flush());
  const uint32_t lost = s_lost.load();
  if (lost > s_lost_logged)
  {
    LOGW(kTag, "AP client events lost in this AP run: %lu", static_cast<unsigned long>(lost));
    s_lost_logged = lost;
  }
}

} // namespace net::internal
