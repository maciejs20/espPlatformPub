// startupPortal portal task (Z-853, 0.5.26): runs the exchange the net task hands over - the discovery (fixed name,
// then mDNS, each with its ping) or the name resolution and the registration - so the net task never waits for the
// portal host (see startup_portal.h for the hand-off rules).

#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>

#include "app/app_config.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "portal_reg.h"

// The portal task opens TCP connections: with lwIP core locking connect() runs on the caller's stack, and on a PSRAM
// stack lwip_hook_tcp_isn aborts (docs/contract.md section 8).
static_assert(!cfg::kTaskPortal.psram_stack, "kTaskPortal opens TCP: its stack must be internal RAM");

namespace net::startup_portal
{

namespace
{

// Phase of the hand-off.  Idle -> Queued and Done -> Idle by the net task, Queued -> Done by the portal task; plain
// loads and stores of an SRAM atomic (no read-modify-write), each side changes it only from its own phases.
enum class Phase : uint8_t
{
  Idle,   // no job: the net task may submit one
  Queued, // the job waits for or runs in the portal task
  Done,   // the result is written; the net task reads it and takes the job back
};
std::atomic<uint8_t> s_phase{static_cast<uint8_t>(Phase::Idle)};

// The job of the hand-off: written by the net task before it stores Queued, read by the portal task after it loaded
// Queued and not touched by it after it stored Done (the atomic stores and loads order the plain accesses).
Job *s_job = nullptr;

// Net task only: the portal task handle (nullptr until the first submit()) and whether its start failed (no retry:
// a task that cannot get its stack at the first exchange is a memory shortage the supervisor deals with; every
// later job fails with kPortalNoMemory, visible as portalHttp -2 on the dashboard).
TaskHandle_t s_task = nullptr;
bool s_start_failed = false;

// Loads the phase.
Phase phase()
{
  return static_cast<Phase>(s_phase.load());
}

// Stores the phase.
void set_phase(Phase p)
{
  s_phase.store(static_cast<uint8_t>(p));
}

// Discovery ping at the resolved candidate: true when it answers 200 with the startupPortal service name.
bool run_ping(Job &job, uint32_t ip, uint16_t port)
{
  const HttpResult r = http_exchange(ip, port, portal_reg::kPingPath, nullptr, "", cfg::kPortalPingTimeoutMs,
                                     job.answer, job.answer_cap);
  return r.status == 200 && portal_reg::is_portal_ping(job.answer, r.answer_len, psram::json());
}

// Discovery: the product's fixed name first (skipped when empty or unresolved), then the address an mDNS answer names;
// the first ping that identifies startupPortal wins and its address goes back in job.reg.
void run_discover(Job &job)
{
  uint32_t ip = 0;
  if (job.reg.host[0] != '\0' && resolve(job.reg.host, ip, cfg::kPortalDnsTimeoutMs) &&
      run_ping(job, ip, job.reg.port))
  {
    job.found = true;
    return;
  }
  portal_reg::RegistryUrl announced;
  job.found = mdns_lookup(job.own_ip, reinterpret_cast<uint8_t *>(job.answer), job.answer_cap,
                          cfg::kPortalMdnsTimeoutMs, announced) &&
              resolve(announced.host, ip, cfg::kPortalDnsTimeoutMs) && run_ping(job, ip, announced.port);
  if (job.found)
  {
    job.reg = announced;
  }
}

// Registration at the resolved registry: the status, and for a registered answer its vhost name.
void run_register(Job &job, uint32_t ip)
{
  const HttpResult r = http_exchange(ip, job.reg.port, portal_reg::kRegisterPath, job.body, job.token,
                                     cfg::kPortalRegisterTimeoutMs, job.answer, job.answer_cap);
  job.status = r.status;
  if (portal_reg::is_registered_status(r.status))
  {
    portal_reg::extract_vhost(job.answer, r.answer_len, job.vhost, sizeof job.vhost, psram::json());
  }
}

// One job: a discovery, or a registration after the host name (an unresolved one fails it with kPortalNoHost); the end
// time goes to the schedule.
void run(Job &job)
{
  uint32_t ip = 0;
  if (job.kind == portal_reg::Action::Discover)
  {
    run_discover(job);
  }
  else if (!resolve(job.reg.host, ip, cfg::kPortalDnsTimeoutMs))
  {
    job.status = kPortalNoHost;
  }
  else
  {
    run_register(job, ip);
  }
  job.done_ms = millis();
}

// Body of the portal task: waits for a job (woken by submit(), at most cfg::kPortalWorkerWaitMs between watchdog
// feeds), runs it under stage net_portal and marks it done.  A wake without a queued job (timeout) only feeds.
void task(void *)
{
  supervisor::register_task(supervisor::Task::Portal);
  // The lwIP per-task semaphore now, next to the stack, not at the first connect (Z-742).
  sockets::prepare_task();
  for (;;)
  {
    supervisor::feed(supervisor::Task::Portal);
    supervisor::mark(supervisor::Task::Portal, supervisor::Stage::Idle);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(cfg::kPortalWorkerWaitMs));
    if (phase() != Phase::Queued)
    {
      continue;
    }
    supervisor::mark(supervisor::Task::Portal, supervisor::Stage::NetPortal);
    run(*s_job);
    supervisor::feed(supervisor::Task::Portal);
    set_phase(Phase::Done);
  }
}

// Starts the portal task once; true while it runs.
bool ensure_task()
{
  if (s_task != nullptr)
  {
    return true;
  }
  if (s_start_failed)
  {
    return false;
  }
  if (!task_start::start(cfg::kTaskPortal, task, nullptr, &s_task))
  {
    s_task = nullptr;
    s_start_failed = true;
    return false;
  }
  return true;
}

} // namespace

// Publishes the job and wakes the task (a lost wake-up only delays the job to the task's next timeout).
bool submit(Job *job)
{
  if (phase() != Phase::Idle || !ensure_task())
  {
    return false;
  }
  s_job = job;
  set_phase(Phase::Queued);
  xTaskNotifyGive(s_task);
  return true;
}

// The portal task stored Done after the last write of the result.
bool job_done()
{
  return phase() == Phase::Done;
}

// Back to Idle: the portal task stopped using the job when it stored Done.
void job_release()
{
  if (phase() != Phase::Done)
  {
    return;
  }
  s_job = nullptr;
  set_phase(Phase::Idle);
}

} // namespace net::startup_portal
