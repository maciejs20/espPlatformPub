// CPU load of the cores and tasks from the FreeRTOS run-time counters (see cpu_load.h): a sample every
// cfg::kCpuLoadPeriodMs in the esp_timer task (core 0) while the load is requested, the result of the last window
// as a snapshot under a mutex.  The task list comes from a full walk (uxTaskGetSystemState(): it measures the free
// stack of every task inside the kernel lock, about 5 ms on a classic ESP32 at 160 MHz, Z-771) only when the task set
// changed; the other samples read the cached tasks one by one without the stack scan (a few hundred us, preemptible
// between tasks).
// Moved from a product into the shared tree in 0.9.9 unchanged in behaviour; esp_timer task and any reader task.
// Since 0.11.0 a second, always-running timer reads only the idle run-time counter of each core every second and
// keeps the 1 min / 15 min / 1 h averages (lib/core/cpu_stats cpu_avg.h); it never walks the task lists (Z-200).

#include "core/cpu_load.h"

#include <esp_pm.h>
#include <esp_timer.h>
#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "cpu_avg.h"
#include "cpu_stats.h"
#include "pm_stats.h"

namespace cpu_load
{

namespace
{

constexpr const char *kTag = "cpu";

static_assert(kCores == portNUM_PROCESSORS, "cpu_load: core count mismatch");
static_assert(kNameMax == configMAX_TASK_NAME_LEN, "cpu_load: task name length mismatch");

// Period of the averages sampler (0.11.0): one second keeps the one-minute slots exact to a second for the price of
// two counter reads per second (no kernel lock, no task walk, Z-200).  A platform value like the crash retry delay,
// not a product constant: both products show the same windows.
constexpr uint32_t kAvgPeriodMs = 1000;

// Idle run-time counter of the SDK package (configRUN_TIME_COUNTER_TYPE: 32 bits of esp_timer microseconds in
// esp32-3.3.8-h-panel.2, CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U32; it wraps after about 71 min).
using IdleCounter = configRUN_TIME_COUNTER_TYPE;

// Work buffers of the sampling: the task states of the walk (the cached task list), the task names copied at the
// walk (the lookup key of the cached list) and the per-task samples and loads of one window.
struct Work
{
  TaskStatus_t status[cfg::kCpuLoadMaxTasks];
  char names[cfg::kCpuLoadMaxTasks][kNameMax];
  cpustats::Sample prev[cfg::kCpuLoadMaxTasks];
  cpustats::Sample now[cfg::kCpuLoadMaxTasks];
  cpustats::Load loads[cfg::kCpuLoadMaxTasks];
};

// Used only by the esp_timer task, so without a lock.  Allocated (PSRAM first) when the sampling starts because the
// load is looked at, freed when it pauses: nobody looking means no memory held.  The walk writes the task states
// inside its critical section through the cache, which stays on in this SDK.  nullptr = not sampling.
Work *s_w = nullptr;
size_t s_prev_count = 0;
uint32_t s_prev_time_us = 0;
bool s_alloc_failed_logged = false;
bool s_have_prev = false;
bool s_overflow_logged = false;
uint32_t s_walk_us_max = 0;    // longest uxTaskGetSystemState() so far [us]
uint32_t s_refresh_us_max = 0; // longest task-by-task read of the cached list so far [us]
size_t s_cached = 0;           // tasks in s_w->status of the last full walk; 0 = no cached list
esp_timer_handle_t s_timer = nullptr;
bool s_paused = true; // esp_timer task only: sampling stopped because nobody looked at the load

// Last request of the load (note_viewed(), httpd) for the esp_timer task: load/store only, internal RAM.
std::atomic<bool> s_viewed{false};
std::atomic<uint32_t> s_last_view_ms{0};

// Averages sampler, esp_timer task only (both timers run there, one after the other): the minute ring, the counters
// and the clock of the previous second, and the last means copied into every published snapshot.
esp_timer_handle_t s_avg_timer = nullptr;
cpustats::LoadAverages s_avg;
IdleCounter s_avg_idle[kCores] = {};
uint64_t s_avg_time_us = 0;
bool s_avg_have_prev = false;
Snapshot s_avg_result; // only the avg_* fields are used

// Result for other tasks - a copy under the mutex.
SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
Snapshot s_snapshot;

// Task status of task number `id` in the last sample of `count` tasks; null when the task is gone.  s_w allocated.
const TaskStatus_t *find_status(uint32_t id, size_t count)
{
  for (size_t i = 0; i < count; ++i)
  {
    if (s_w->status[i].xTaskNumber == id)
    {
      return &s_w->status[i];
    }
  }
  return nullptr;
}

// Task status of the task with handle `handle` in the last sample of `count` tasks; null when it is not there.
// s_w allocated.
const TaskStatus_t *find_handle(TaskHandle_t handle, size_t count)
{
  for (size_t i = 0; i < count; ++i)
  {
    if (s_w->status[i].xHandle == handle)
    {
      return &s_w->status[i];
    }
  }
  return nullptr;
}

// Copies the averages of `from` into `to`.
void copy_avg(Snapshot &to, const Snapshot &from)
{
  to.avg_valid = from.avg_valid;
  to.avg_covered_s = from.avg_covered_s;
  std::memcpy(to.avg_permille, from.avg_permille, sizeof(to.avg_permille));
}

// Stores the result of a window under the mutex, with the latest averages; a busy lock keeps the previous result.
// esp_timer task.
void publish(const Snapshot &next)
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kCpuLoadPublishWaitMs));
  if (lock.locked())
  {
    s_snapshot = next;
    copy_avg(s_snapshot, s_avg_result);
  }
}

// Averages timer callback (esp_timer task, every kAvgPeriodMs, also while nobody looks): reads the idle run-time
// counter of each core and the clock, adds the second to the minute ring, recomputes the three window means and
// stores them in the published result (a busy lock leaves them for the next second).  The counter of an idle task
// that runs at the moment counts up to its last switch; the error is bounded by that run and does not add up over a
// window (the differences telescope).
void on_avg_timer(void *)
{
  const uint64_t now_us = static_cast<uint64_t>(esp_timer_get_time());
  IdleCounter idle[kCores];
  for (size_t core = 0; core < kCores; ++core)
  {
    idle[core] = ulTaskGetIdleRunTimeCounterForCore(static_cast<BaseType_t>(core));
  }
  if (s_avg_have_prev)
  {
    uint64_t idle_us[kCores];
    for (size_t core = 0; core < kCores; ++core)
    {
      idle_us[core] = cpustats::counter_delta<IdleCounter>(s_avg_idle[core], idle[core]);
    }
    s_avg.add(now_us - s_avg_time_us, idle_us);
    for (size_t w = 0; w < cpustats::kAvgWindows; ++w)
    {
      const cpustats::AvgWindow m = s_avg.mean(cpustats::kAvgWindowMs[w]);
      for (size_t core = 0; core < kCores; ++core)
      {
        s_avg_result.avg_permille[core][w] = m.permille[core];
      }
      s_avg_result.avg_covered_s = m.covered_ms / 1000u; // the last window is the longest
    }
    s_avg_result.avg_valid = true;
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kCpuLoadPublishWaitMs));
    if (lock.locked())
    {
      copy_avg(s_snapshot, s_avg_result);
    }
  }
  std::memcpy(s_avg_idle, idle, sizeof(s_avg_idle));
  s_avg_time_us = now_us;
  s_avg_have_prev = true;
}

// Creates and starts periodic timer `name` calling `cb` every `period_ms` in the esp_timer task (missed periods
// skipped); logs when it does not start.  Setup.
void start_timer(esp_timer_handle_t &handle, esp_timer_cb_t cb, const char *name, uint32_t period_ms)
{
  esp_timer_create_args_t args = {};
  args.callback = cb;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = name;
  args.skip_unhandled_events = true;
  esp_err_t err = esp_timer_create(&args, &handle);
  if (err == ESP_OK)
  {
    err = esp_timer_start_periodic(handle, static_cast<uint64_t>(period_ms) * 1000u);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "%s timer not started: %s", name, esp_err_to_name(err));
  }
}

// Full walk: the states of every task (with the free stack scan, inside the kernel lock) into s_w->status, their
// names copied as the keys of the cached list; returns the task count, 0 when more than cfg::kCpuLoadMaxTasks
// tasks run.  Its duration is logged at debug level only when it sets a new maximum
// (Z-200, op. 2026-11-01).  s_w allocated.
UBaseType_t full_walk()
{
  const uint32_t start_us = static_cast<uint32_t>(esp_timer_get_time());
  const UBaseType_t count = uxTaskGetSystemState(s_w->status, cfg::kCpuLoadMaxTasks, nullptr);
  const uint32_t walk_us = static_cast<uint32_t>(esp_timer_get_time()) - start_us;
  if (cpustats::note_max(s_walk_us_max, walk_us))
  {
    LOGD(kTag, "task list walk: new max %lu us", static_cast<unsigned long>(walk_us));
  }
  // The names are copied at once: pcTaskName points into the task block.
  for (UBaseType_t i = 0; i < count; ++i)
  {
    std::strncpy(s_w->names[i], s_w->status[i].pcTaskName, kNameMax - 1);
    s_w->names[i][kNameMax - 1] = '\0';
  }
  s_cached = count;
  return count;
}

// Reads the cached tasks one by one (Z-771): each name is looked up again (xTaskGetHandle(), a short lock per
// task) and, when it still gives the cached handle, the state is read through it without the stack scan and without
// the state lookup.  false (a full walk follows) when a task is gone or is another task of that name.  A task deleted
// on the other core between its lookup and its read (a window of a few microseconds) is read from its freed block
// (heap memory stays mapped: no fault, at worst one wrong row in that window); the next sample sees the changed task
// count and walks again.  The same holds for the names copied after a full walk.  s_w allocated, s_cached > 0.
bool read_cached()
{
  const uint32_t start_us = static_cast<uint32_t>(esp_timer_get_time());
  for (size_t i = 0; i < s_cached; ++i)
  {
    TaskStatus_t &st = s_w->status[i];
    const TaskHandle_t cached = st.xHandle;
    const uint32_t cached_id = st.xTaskNumber;
    const TaskHandle_t found = xTaskGetHandle(s_w->names[i]);
    const bool same = found != nullptr && found == cached;
    if (same)
    {
      vTaskGetInfo(found, &st, pdFALSE, eRunning);
    }
    if (!cpustats::entry_current(same, cached_id, st.xTaskNumber))
    {
      return false;
    }
  }
  const uint32_t read_us = static_cast<uint32_t>(esp_timer_get_time()) - start_us;
  if (cpustats::note_max(s_refresh_us_max, read_us))
  {
    LOGD(kTag, "task list read: new max %lu us (%u tasks)", static_cast<unsigned long>(read_us),
         static_cast<unsigned>(s_cached));
  }
  return true;
}

// Task states of this sample into s_w->status: the cached list while the task set is unchanged, otherwise a full
// walk; returns the task count (0 = too many tasks).  s_w allocated.
UBaseType_t read_tasks()
{
  if (cpustats::cache_usable(s_cached, uxTaskGetNumberOfTasks()) && read_cached())
  {
    return static_cast<UBaseType_t>(s_cached);
  }
  return full_walk();
}

// Takes the task states and computes, against the previous sample, the load of each core (1000 minus its idle share)
// and of each task in per mille; the first sample only starts the window.
void sample()
{
  // The task counters count microseconds of esp_timer (CONFIG_FREERTOS_RUN_TIME_STATS_USING_ESP_TIMER): the
  // window is measured with the same clock, cut to 32 bits like the counters.
  if (s_w == nullptr)
  {
    return;
  }
  const uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
  const UBaseType_t count = read_tasks();
  if (count == 0)
  {
    if (!s_overflow_logged)
    {
      LOGW(kTag, "more than %u tasks - load not measured", static_cast<unsigned>(cfg::kCpuLoadMaxTasks));
      s_overflow_logged = true;
    }
    s_have_prev = false;
    return;
  }
  for (UBaseType_t i = 0; i < count; ++i)
  {
    s_w->now[i] = cpustats::Sample{s_w->status[i].xTaskNumber, s_w->status[i].ulRunTimeCounter};
  }

  if (s_have_prev)
  {
    const uint32_t elapsed_us = now_us - s_prev_time_us;
    const size_t n =
        cpustats::compute(s_w->prev, s_prev_count, s_w->now, count, elapsed_us, s_w->loads, cfg::kCpuLoadMaxTasks);
    Snapshot next;
    next.valid = true;
    next.window_ms = elapsed_us / 1000;
    for (size_t core = 0; core < kCores; ++core)
    {
      const TaskHandle_t idle = xTaskGetIdleTaskHandleForCore(static_cast<BaseType_t>(core));
      const TaskStatus_t *idle_st = find_handle(idle, count);
      next.core_permille[core] =
          cpustats::core_permille(s_w->loads, n, idle_st != nullptr, idle_st != nullptr ? idle_st->xTaskNumber : 0);
    }
    cpustats::sort_desc(s_w->loads, n);
    for (size_t i = 0; i < n && next.task_count < kTopTasks; ++i)
    {
      const TaskStatus_t *st = find_status(s_w->loads[i].id, count);
      if (st == nullptr)
      {
        continue;
      }
      TaskLoad &t = next.tasks[next.task_count++];
      std::strncpy(t.name, s_w->names[st - s_w->status], sizeof(t.name) - 1);
      t.core = cpustats::pinned_core(static_cast<int32_t>(xTaskGetCoreID(st->xHandle)),
                                     static_cast<int32_t>(tskNO_AFFINITY));
      t.prio = static_cast<uint8_t>(st->uxCurrentPriority);
      t.permille = s_w->loads[i].permille;
    }
    publish(next);
  }

  std::memcpy(s_w->prev, s_w->now, count * sizeof(s_w->now[0]));
  s_prev_count = count;
  s_prev_time_us = now_us;
  s_have_prev = true;
}

// Milliseconds of the esp_timer clock (the same clock in note_viewed() and on_timer()).
uint32_t now_ms()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

// Allocates the work buffers when the sampling starts; false (logged once) without memory, the load then stays
// "not measured" and the next period tries again.  esp_timer task.
bool ensure_work()
{
  if (s_w != nullptr)
  {
    return true;
  }
  s_w = static_cast<Work *>(psram::allocate(sizeof(Work), "cpu load work", kTag));
  if (s_w == nullptr && !s_alloc_failed_logged)
  {
    s_alloc_failed_logged = true;
    LOGE(kTag, "no memory for the task states (%u B) - load not measured", static_cast<unsigned>(sizeof(Work)));
  }
  return s_w != nullptr;
}

// Timer callback (esp_timer task, core 0): one sample per period while the load is looked at (the work buffers
// allocated on the first one); on the first period without a viewer the window and the published result are
// dropped (no stale load on the next request) and the buffers freed.
void on_timer(void *)
{
  if (!cpustats::sampling_wanted(s_viewed.load(), s_last_view_ms.load(), now_ms(), cfg::kCpuLoadViewWindowMs))
  {
    if (!s_paused)
    {
      s_paused = true;
      s_have_prev = false;
      s_cached = 0;
      psram::release(s_w);
      s_w = nullptr;
      publish(Snapshot{});
    }
    return;
  }
  s_paused = false;
  if (ensure_work())
  {
    sample();
  }
}

#if CONFIG_PM_PROFILING
// Size of the text buffer of esp_pm_dump_locks() [B]: the header of about 140 B, one lock line of 85 B per power
// management lock and the mode table of about 250 B.  An image holds a handful of locks (static analysis of a
// product image 2026-11-26: rtos0, rtos1, the UART driver, the AES pair; other drivers and Wi-Fi add a few), so
// about 1.2 KB at 10 locks; 4096 leaves room for about 40.  A longer text is refused (the table at its end would be
// cut), not grown: one warning tells to raise it.
constexpr size_t kPmDumpMax = 4096;

bool s_pm_warned = false;    // one warning per boot when the time per clock cannot be read
bool s_locks_warned = false; // one warning per boot when the lock table cannot be read

// Logs the first failure of this boot of the part `what` with its reason (`warned` is that part's flag); later ones
// stay silent.  Any task.
void warn_pm_once(bool &warned, const char *what, const char *reason)
{
  if (!warned)
  {
    warned = true;
    LOGW(kTag, "%s not read: %s", what, reason);
  }
}

constexpr const char *kClockPart = "time per clock"; // log names of the two parts of the dump
constexpr const char *kLocksPart = "lock table";

// Parses the dump `text` and writes the "clock" object with its "locks" array into `o`; a failed part is warned
// once per boot.  Any task.
void fill_clock_text(JsonObject o, std::string_view text)
{
  const pmstats::Stats stats = pmstats::parse(text);
  if (!stats.valid())
  {
    warn_pm_once(s_pm_warned, kClockPart, pmstats::error_name(stats.error));
    return;
  }
  JsonObject clock = o["clock"].to<JsonObject>();
  pmstats::fill_json(clock, stats);
  const pmstats::Locks locks = pmstats::find_locks(text);
  if (locks.valid())
  {
    pmstats::fill_locks_json(clock, locks);
  }
  else
  {
    warn_pm_once(s_locks_warned, kLocksPart, pmstats::lock_error_name(locks.error));
  }
}

// Writes the "clock" object (time per CPU clock since boot and, since 0.50.0, its "locks" array, docs/contract.md
// section 18) into `o` from the text of esp_pm_dump_locks() in a buffer allocated for this call (PSRAM first) and
// freed before return; nothing when it cannot be read or parsed, no "locks" when only the lock table cannot be
// parsed (each warned once per boot).  Cost: the call takes the PM lock list mutex and briefly the PM
// mode spinlock (interrupts of this core masked for a copy of a few words) and prints about 1 KB through stdio; it
// runs only from the status reply.  Any task, not an ISR.
void fill_clock(JsonObject o)
{
  char *buf = static_cast<char *>(psram::allocate(kPmDumpMax));
  if (buf == nullptr)
  {
    warn_pm_once(s_pm_warned, kClockPart, "no memory");
    return;
  }
  size_t len = 0;
  FILE *f = fmemopen(buf, kPmDumpMax, "w");
  if (f != nullptr)
  {
    const esp_err_t err = esp_pm_dump_locks(f);
    std::fclose(f);
    len = err == ESP_OK ? strnlen(buf, kPmDumpMax) : 0;
  }
  if (len == 0 || len >= kPmDumpMax - 1)
  {
    warn_pm_once(s_pm_warned, kClockPart, len == 0 ? "dump failed" : "dump longer than the buffer");
  }
  else
  {
    fill_clock_text(o, std::string_view(buf, len));
  }
  psram::release(buf);
}
#endif

} // namespace

// Creates the mutex and starts the periodic sampling timer (the work buffers come with the first viewer) and the
// always-running averages timer.  Once at start, before the web server.  Without the sampling timer (logged) the
// load stays "not measured" (snapshot().valid false); without the averages timer (logged) the rows carry no
// averages; the product works on.
void init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  if (s_timer == nullptr)
  {
    start_timer(s_timer, on_timer, "cpu_load", cfg::kCpuLoadPeriodMs);
  }
  if (s_avg_timer == nullptr)
  {
    start_timer(s_avg_timer, on_avg_timer, "cpu_avg", kAvgPeriodMs);
  }
}

// Copy of the result of the last window; when the lock stays busy an empty result with read_ok false (Z-165).
// Any task.
Snapshot snapshot()
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kCpuLoadSnapshotWaitMs));
  if (!lock.locked())
  {
    Snapshot busy;
    busy.read_ok = false;
    return busy;
  }
  return s_snapshot;
}

// Stores the request time; the timer reads it at its next period.
void note_viewed()
{
  s_last_view_ms.store(now_ms());
  s_viewed.store(true);
}

// The request keeps the sampling running (it pauses without viewers, Z-200); then the snapshot as JSON and, on
// images with CONFIG_PM_PROFILING (esp32s3 since SDK package esp32-3.3.8-h-panel.4), the time per clock.
void fill_cpu(JsonObject o, CoreLabel label)
{
  note_viewed();
  cpuload::fill_json(o, snapshot(), label);
#if CONFIG_PM_PROFILING
  fill_clock(o);
#endif
}

} // namespace cpu_load
