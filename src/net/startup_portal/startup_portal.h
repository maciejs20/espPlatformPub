#pragma once

// startupPortal self-registration of the panel (net module only; public state: net::portal_status() in net.h).
//
// The panel registers itself at startupPortal like the Node portalAgent (rule "startup-portal.md", section "ESP32
// devices", op. 2026-10-25): slug and name = the host name, group "Dom", icon "home", target http://<own uplink
// address>:80, health GET /health/live.  The registry is the portal_url setting, or, when it is empty, the portal
// found by GET /api/register/ping at the product's fixed portal name (net::portal_discovery_host() of net/product_net.h,
// "" = no name step), then at the address and port a one-shot mDNS query for `_startup-portal._tcp.local` names (rule
// "startup-portal.md", ESP32 devices, op. 2026-10-31; op. 2026-11-02: never assumed on the MQTT broker host).
// The schedule, the texts and the checks are in lib/net/net_portal_reg (portal_reg::Scheduler, portal_reg::Handoff);
// this module runs the schedule in the net task, the exchanges in the portal task and publishes the snapshot.
//
// Threads (Z-853, 0.5.26):
//  - net task: init(), settings_changed(), note_uplink(), step(), submit(), job_done(), job_release().  It owns the
//    schedule, the uplink decision, the settings copy s_ctx.cfg, the job block and the snapshot (published under the
//    net lock s_mutex with a timeout; other tasks read it through net::portal_status()).
//  - portal task (cfg::kTaskPortal, created by submit() at the first exchange and kept): runs one handed-over job -
//    the name resolution of the host (at most cfg::kPortalDnsTimeoutMs, none for an IPv4 address), then the ping
//    (cfg::kPortalPingTimeoutMs) or the registration (cfg::kPortalRegisterTimeoutMs), each with one deadline for
//    connect, send and read; a discovery whose name step finds nothing runs the mDNS lookup (cfg::kPortalMdnsTimeoutMs)
//    and pings the address it names - and writes only the result fields of that job.  resolve(), mdns_lookup() and
//    http_exchange() run only there.  The watchdog (Task::Portal) is fed before every blocking step; stage net_portal
//    during the job.
//  - Hand-off: one job at a time through an SRAM atomic phase (Idle -> Queued by the net task, Queued -> Done by the
//    portal task, Done -> Idle by the net task); the job holds its own copies of the host, the token and the body, so
//    the portal task never reads the net task state.
//
// Blocking: the net task never waits for the portal host; it collects a finished job on its next snapshot pass
// (about 1 s).  While the job of the current schedule runs the schedule is not polled (portal_reg::Handoff), so the
// schedule sees the same order as when the exchange blocked the net task.  The portal task blocks for at most one
// job: a registration at most 5 s against a host that does not answer, a discovery at most the name step (DNS + ping)
// plus the mDNS step (lookup + ping of an address), 6.5 s with a 2 s DNS and 1.5 s ping and mDNS timeouts; every step
// feeds the watchdog.

#include <cstddef>
#include <cstdint>

#include "net/net.h"
#include "portal_reg.h"

namespace net::startup_portal
{

// Publishes the first snapshot from the settings copy (net task start, after load_settings()).
void init();

// The settings of the registration may have changed (portal fields, host name): the net task copy is
// fresh (load_settings() done by the caller); the schedule starts anew and a job still running is dropped when it
// ends.
void settings_changed();

// Keeps the own uplink address of `st` (the snapshot update_snapshot() just built) for the next step(); only the
// address text and the decision whether the panel may register, so the full snapshot is not kept.
void note_uplink(const Status &st);

// One pass: collects a finished job, then polls the schedule from the last noted uplink and the settings copy and
// hands at most one new job to the portal task.  Never blocks on the portal host.  Call from the net task loop
// outside update_snapshot() (the net lock must be free); not while the network is shut down.
void step(uint32_t now);

// --- the job handed to the portal task (portal_task.cpp) ---

// One exchange with its inputs (written by the net task before submit()) and its result (written by the portal task
// before the job is done).  Lives at the start of one work block of the net task; `body` and `answer` point behind
// it into the same block.
struct Job
{
  portal_reg::Action kind = portal_reg::Action::None; // Discover (ping) or Register
  portal_reg::RegistryUrl reg;                        // the name candidate ("" = none) or the registry in use
  uint32_t own_ip = 0;                                // own uplink address (host order): interface of the mDNS query
  char token[portal_reg::kTokenMax + 1] = {};         // Bearer token of the registration ("" = none)
  char *body = nullptr;                               // registration body (NUL-terminated); nullptr for a ping
  char *answer = nullptr;                             // answer buffer of `answer_cap` bytes
  std::size_t answer_cap = 0;
  // --- result (portal task) ---
  int16_t status = 0;                         // registration: the HTTP status or a kPortal* value
  bool found = false;                         // discovery: a ping answer identified startupPortal at `reg`
  char vhost[portal_reg::kVhostMax + 1] = {}; // registration: the vhost name of a registered answer ("" = none)
  uint32_t done_ms = 0;                       // millis() at the end of the exchange
};

// Hands `job` to the portal task, starting the task at the first call.  False when a job is still in flight or the
// task could not be started (one attempt per boot, logged by core/task_start); `job` then stays with the caller.
// Net task; `job` must stay valid and untouched until job_done().
bool submit(Job *job);

// True when the portal task has finished the job handed over by submit(); its result may then be read.  Net task.
bool job_done();

// Takes the finished job back: the portal task no longer refers to it, the caller may free its block and submit the
// next one.  Net task, only after job_done().
void job_release();

// --- exchanges (portal_http.cpp, portal task) ---

// Result of one HTTP exchange: the HTTP status (> 0) or a kPortal* transport value, and the answer length.
struct HttpResult
{
  int16_t status = 0;
  std::size_t answer_len = 0;
};

// One HTTP exchange with the registry at IPv4 `ip` (host order) and `port`: GET `path` (body nullptr) or POST of
// `body` as JSON with the Bearer `token` (empty = none).  At most `answer_cap - 1` bytes of the answer are kept in
// `answer` (NUL-terminated).  The whole exchange has one deadline of `budget_ms`; the socket is counted under
// sockets::Service::Portal and taken only when the borrowed reserve has one free.  Portal task.
HttpResult http_exchange(uint32_t ip, uint16_t port, const char *path, const char *body, const char *token,
                         uint32_t budget_ms, char *answer, std::size_t answer_cap);

// --- mDNS lookup (portal_mdns.cpp, portal task) ---

// Sends one mDNS query for the portal's service type on the interface of `own_ip` (host order) and reads the answers
// into `buf` of `cap` bytes for at most `budget_ms` (feeding the watchdog before every wait); the first answer that
// portal_reg::parse_mdns_answer() accepts gives `out` (dotted address, port).  The UDP socket is counted under
// sockets::Service::Portal, taken only when the portal client may open one, and closed before the return.  False when
// no valid answer came in time or the socket could not be used.  Portal task.
bool mdns_lookup(uint32_t own_ip, uint8_t *buf, std::size_t cap, uint32_t budget_ms, portal_reg::RegistryUrl &out);

// --- name resolution (portal_dns.cpp, portal task) ---

// Resolves `host` to an IPv4 address (host order) into `ip`: an IPv4 text at once, a name through the lwIP DNS
// client in the tcpip thread, waited for at most `timeout_ms` in steps of cfg::kPortalDnsPollMs (feeding the
// watchdog).  False when it does not resolve in time, the previous lookup has not started yet, or the name is too
// long.  Portal task.
bool resolve(const char *host, uint32_t &ip, uint32_t timeout_ms);

} // namespace net::startup_portal
