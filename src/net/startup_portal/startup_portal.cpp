// startupPortal self-registration of the panel: the net task side of portal_reg::Scheduler - inputs from the network
// snapshot and the settings copy, the jobs handed to the portal task and their results, the logs and the published
// snapshot (see startup_portal.h for the thread and hand-off rules).

#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <esp_random.h>

#include <cstdio>
#include <cstring>
#include <new>

#include "copy_bounded.h"
#include "app/app_config.h"
#include "core/build_info.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "net/internal/state.h"
#include "net/product_net.h"
#include "portal_handoff.h"
#include "portal_reg.h"
#include "settings_model.h"

namespace net::startup_portal
{

namespace
{

constexpr const char *kTag = "portal";
// Wait for the net lock while publishing (the same wait as the other writers of the net snapshot).
constexpr TickType_t kPublishWait = pdMS_TO_TICKS(50);

// Net task only: the schedule, the discovered registry (valid while s_sched.registry_known()), the snapshot waiting
// to be published (a busy lock leaves it for the next pass).
portal_reg::Scheduler s_sched;
portal_reg::RegistryUrl s_found;
bool s_dirty = true;
// Net task only: the hand-off bookkeeping of the job in flight and the work block that holds the job (Job at its
// start, then the body and the answer); the block is freed when the job is collected.
portal_reg::Handoff s_handoff;
psram::Array<char> s_block;
// The uplink noted from the last snapshot (net task only): may register, own address text and number.
bool s_up = false;
char s_own_ip[16] = {};
uint32_t s_own_ip_num = 0;
// Portal name of the running discovery round (net::portal_discovery_host() copied at its start, "" = none), for the
// not-found log: the settings copy may change during the round.
char s_disc_name[portal_reg::kHostMax + 1] = {};

// Written by the net task under internal::s_mutex, read by portal_status() under the same lock.
PortalStatus s_pub;

// Copies `src` into `dst` of `N` bytes, cut and always terminated.
template <std::size_t N> void copy_text(char (&dst)[N], const char *src)
{
  core_text::copy_bounded(dst, src, N - 1);
  dst[N - 1] = '\0';
}

// The registry the next registration uses: the portal_url setting, else the discovered one.  False when neither is
// known (a stored URL that no longer parses counts as unknown).
bool registry_in_use(portal_reg::RegistryUrl &out)
{
  const char *url = internal::s_ctx.cfg.portal_url;
  if (url[0] != '\0')
  {
    return portal_reg::parse_registry_url(url, out);
  }
  if (s_sched.registry_known())
  {
    out = s_found;
    return true;
  }
  return false;
}

// Publishes the state, the settings mirror and the registry in use under the net lock; the vhost is cleared outside
// the Registered state.  A busy lock keeps s_dirty for the next pass.
void publish()
{
  portal_reg::RegistryUrl reg;
  const bool have_reg = registry_in_use(reg);
  rtos::MutexLock lock(internal::s_mutex, kPublishWait);
  if (!lock.locked())
  {
    return;
  }
  const settings::Settings &c = internal::s_ctx.cfg;
  s_pub.read = true;
  s_pub.enabled = c.portal_enabled;
  s_pub.token_set = c.portal_token[0] != '\0';
  s_pub.state = s_sched.state();
  s_pub.http_status = static_cast<int16_t>(s_sched.http_status());
  copy_text(s_pub.url, c.portal_url);
  if (!have_reg || portal_reg::format_base_url(reg, s_pub.registry, sizeof s_pub.registry) == 0)
  {
    s_pub.registry[0] = '\0';
  }
  if (s_pub.state != PortalState::Registered)
  {
    s_pub.vhost[0] = '\0';
  }
  s_dirty = false;
}

// Stores the vhost name of a registered answer in the snapshot.
void publish_vhost(const char *vhost)
{
  rtos::MutexLock lock(internal::s_mutex, kPublishWait);
  if (lock.locked())
  {
    copy_text(s_pub.vhost, vhost);
  }
}

// The own uplink address (text and host-order number) from the snapshot: the entry of the uplink link while it is up
// with an address, in normal network mode (no service mode, no AP-only or factory AP of the crash escalation).  False
// otherwise - no registration then.
bool own_address(const Status &st, const char *&text, uint32_t &ip)
{
  if (!st.uplink_up || st.service_mode || st.uplink == Link::None ||
      supervisor::net_mode() != supervisor::NetMode::Normal)
  {
    return false;
  }
  for (const LinkStatus &l : st.links)
  {
    if (l.link == st.uplink && l.state == LinkState::Up && l.has_ip)
    {
      text = l.ip;
      return settings::parse_ipv4(l.ip, ip);
    }
  }
  return false;
}

// Result of a discovery (`cand`: the registry that answered when found) ended at `done_ms`: to the schedule and, when
// it is worth it (found, or the first "not found" of an episode), to the log with the places tried.
void discovery_result(bool found, const portal_reg::RegistryUrl &cand, uint32_t done_ms)
{
  if (found)
  {
    s_found = cand;
  }
  s_dirty = true;
  if (!s_sched.discovery_done(found, done_ms, esp_random()))
  {
    return;
  }
  if (found)
  {
    LOGI(kTag, "found at %s:%u", cand.host, static_cast<unsigned>(cand.port));
  }
  else
  {
    LOGW(kTag, "not found (%s%smDNS); set the portal URL", s_disc_name, s_disc_name[0] != '\0' ? ", " : "");
  }
}

// Result of a registration at `reg` ended at `done_ms` (the HTTP status or a kPortal* value; `vhost` of a registered
// answer): the vhost to the snapshot, the status to the schedule and, when it is worth it, to the log.
void register_result(int16_t status, const portal_reg::RegistryUrl &reg, const char *vhost, uint32_t done_ms)
{
  if (portal_reg::is_registered_status(status))
  {
    publish_vhost(vhost);
  }
  s_dirty = true;
  const uint32_t fails = s_sched.fail_count();
  if (!s_sched.register_done(status, done_ms, esp_random()))
  {
    return;
  }
  if (portal_reg::is_registered_status(status))
  {
    LOGI(kTag, "%s as '%s' (HTTP %d)", fails > 0 ? "registration restored" : "registered", internal::s_ctx.cfg.hostname,
         static_cast<int>(status));
  }
  else
  {
    LOGW(kTag, "registration failed at %s:%u (result %d, attempt %u)", reg.host, static_cast<unsigned>(reg.port),
         static_cast<int>(status), static_cast<unsigned>(s_sched.fail_count()));
  }
}

// A new job in one work block of `body_bytes` + `answer_bytes` behind the job (PSRAM first), kept in s_block; nullptr
// without memory.
Job *new_job(portal_reg::Action kind, std::size_t body_bytes, std::size_t answer_bytes)
{
  s_block = psram::make_array<char>(sizeof(Job) + body_bytes + answer_bytes);
  if (!s_block)
  {
    return nullptr;
  }
  char *raw = s_block.get();
  Job *job = new (raw) Job();
  job->kind = kind;
  job->body = body_bytes > 0 ? raw + sizeof(Job) : nullptr;
  job->answer = raw + sizeof(Job) + body_bytes;
  job->answer_cap = answer_bytes;
  job->answer[0] = '\0';
  return job;
}

// Hands the job of s_block to the portal task; false (block freed) when the task is busy or not running.
bool hand_over(Job *job)
{
  if (!submit(job))
  {
    s_block.reset();
    return false;
  }
  s_handoff.started();
  return true;
}

// Discovery in the portal task: GET /api/register/ping at the product's portal name (net::portal_discovery_host() of
// net/product_net.h on the settings copy, read at every round; none when it is empty or invalid), then at the address
  // The hook reads the net task's settings copy: a changed name (kChangedPortal) applies at the next round.
void start_discovery()
{
  static_assert(cfg::kPortalAnswerBytes >= cfg::kPortalPingAnswerBytes, "the discovery buffer also holds the ping");
  portal_reg::RegistryUrl cand;
  // The product hook reads the net task's settings copy, so a changed name (kChangedPortal) applies next round.
  if (!portal_reg::discovery_candidate(portal_discovery_host(internal::s_ctx.cfg), cand))
  {
    cand.host[0] = '\0';
  }
  std::memcpy(s_disc_name, cand.host, sizeof(s_disc_name));
  Job *job = new_job(portal_reg::Action::Discover, 0, cfg::kPortalAnswerBytes);
  if (job != nullptr)
  {
    job->reg = cand;
    job->own_ip = s_own_ip_num;
    if (hand_over(job))
    {
      return;
    }
  }
  discovery_result(false, cand, millis());
}

// Fills a registration job for `reg` from the settings copy: the body (false when it does not fit) and the token,
// which goes only to the configured portal_url, never to a discovered registry.
bool fill_registration(Job &job, const portal_reg::RegistryUrl &reg, const char *own_ip)
{
  const settings::Settings &c = internal::s_ctx.cfg;
  const portal_reg::Registration entry{c.hostname, c.hostname, own_ip, build_info::version(),
                                         portal_description()};
  if (portal_reg::build_register_body(entry, job.body, cfg::kPortalBodyBytes) == 0)
  {
    return false;
  }
  job.reg = reg;
  if (portal_reg::send_token(c.portal_url[0] != '\0', c.portal_token[0] != '\0'))
  {
    copy_text(job.token, c.portal_token);
  }
  else
  {
    job.token[0] = '\0';
  }
  return true;
}

// POST /api/register of the panel's entry at the registry in use, in the portal task; without a registry, a work
// block, a body that fits or the task the result is given at once (kPortalNoHost, kPortalNoMemory, kPortalNoBody).
void start_registration(const char *own_ip)
{
  portal_reg::RegistryUrl reg;
  if (!registry_in_use(reg))
  {
    register_result(kPortalNoHost, reg, "", millis());
    return;
  }
  Job *job = new_job(portal_reg::Action::Register, cfg::kPortalBodyBytes, cfg::kPortalAnswerBytes);
  if (job == nullptr)
  {
    register_result(kPortalNoMemory, reg, "", millis());
    return;
  }
  if (!fill_registration(*job, reg, own_ip))
  {
    s_block.reset();
    register_result(kPortalNoBody, reg, "", millis());
    return;
  }
  if (!hand_over(job))
  {
    register_result(kPortalNoMemory, reg, "", millis());
  }
}

// A job the portal task finished: its result goes to the schedule unless a settings change restarted the schedule
// meanwhile (portal_reg::Handoff); the block is freed either way.
void collect()
{
  if (!s_handoff.busy() || !job_done())
  {
    return;
  }
  const Job &job = *reinterpret_cast<const Job *>(s_block.get());
  if (s_handoff.finished())
  {
    if (job.kind == portal_reg::Action::Discover)
    {
      discovery_result(job.found, job.reg, job.done_ms);
    }
    else
    {
      register_result(job.status, job.reg, job.vhost, job.done_ms);
    }
  }
  job_release();
  s_block.reset();
}

// The schedule's poll from the noted uplink and the settings copy (a state change logged when it stops the
// registration), then the due action handed to the portal task when it is free (else it stays due for a later pass).
void poll_schedule(uint32_t now)
{
  portal_reg::Input in;
  in.enabled = internal::s_ctx.cfg.portal_enabled;
  in.uplink_up = s_up;
  in.ip = s_own_ip_num;
  in.slug_ok = portal_reg::slug_valid(internal::s_ctx.cfg.hostname);
  in.url_configured = internal::s_ctx.cfg.portal_url[0] != '\0';
  const PortalState before = s_sched.state();
  const portal_reg::Action action = s_sched.poll(now, in);
  if (s_sched.state() != before)
  {
    s_dirty = true;
    if (s_sched.state() == PortalState::BadSlug || s_sched.state() == PortalState::BadAddress)
    {
      LOGW(kTag, "not registering: %s ('%s', %s)", portal_reg::state_name(s_sched.state()),
           internal::s_ctx.cfg.hostname, s_own_ip);
    }
  }
  if (action == portal_reg::Action::None || !s_handoff.may_start())
  {
    return;
  }
  if (action == portal_reg::Action::Discover)
  {
    start_discovery();
  }
  else
  {
    start_registration(s_own_ip);
  }
}

} // namespace

// First snapshot from the settings copy.
void init()
{
  s_sched.reset();
  s_dirty = true;
  publish();
}

// Settings changed: the schedule starts anew (a job in flight belongs to the old one and is dropped when it ends) and
// the snapshot follows the new copy.
void settings_changed()
{
  s_sched.reset();
  s_handoff.settings_changed();
  s_dirty = true;
}

// Copies the own address of the snapshot (empty while the panel may not register).
void note_uplink(const Status &st)
{
  const char *text = "";
  uint32_t ip = 0;
  s_up = own_address(st, text, ip);
  s_own_ip_num = s_up ? ip : 0;
  copy_text(s_own_ip, s_up ? text : "");
}

// One pass: a finished job collected, then the schedule polled unless the job of the current schedule still runs;
// never waits for the portal host.
void step(uint32_t now)
{
  collect();
  if (s_handoff.may_poll())
  {
    poll_schedule(now);
  }
  if (s_dirty)
  {
    publish();
  }
}

} // namespace net::startup_portal

namespace net
{

// Copy of the registration snapshot; empty (read = false) when the lock is busy.  Any task.
PortalStatus portal_status()
{
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    return PortalStatus{};
  }
  return startup_portal::s_pub;
}

} // namespace net
