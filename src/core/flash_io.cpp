// Flash I/O task and the link-time wrappers of the five esp_partition flash functions (flash_io.h).

#include "core/flash_io.h"

#include <esp_attr.h>
#include <esp_cpu.h>
#include <esp_memory_utils.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/log.h"
#include "core/task_start.h"
#include "flash_route.h"

namespace flash_io
{
namespace
{

constexpr const char *kTag = "flash_io";

constexpr bool kProxy = kNeeded;

// Requests waiting for the task: one per blocked caller; four cover the PSRAM-stack tasks of a product with room (a
// full queue makes the caller wait for a slot within its own timeout).
constexpr UBaseType_t kQueueDepth = 4;
// Idle wake of the task for its watchdog feed while no request comes; far below the watchdog limit.
constexpr uint32_t kIdleMs = 1000;
static_assert(kIdleMs < cfg::kWdtTimeoutMs, "the flash I/O task feeds in time while idle");
// The caller waits inside its own watchdog period (its task is fed before and after the call).
static_assert(cfg::kFlashIoTimeoutMs < cfg::kWdtTimeoutMs, "a flash I/O wait ends within the watchdog limit");
static_assert(!cfg::kTaskFlashIo.psram_stack, "the flash I/O task needs an internal stack");

// The wrapped functions.
enum class Op : uint8_t
{
  Read,
  ReadRaw,
  Write,
  WriteRaw,
  Erase,
};

// One call, on the caller's stack (PSRAM): the task reads the arguments, writes `result`, then `done` (atomic store and
// load only: compare-and-swap does not work on PSRAM on Xtensa), then notifies `waiter`.
struct Request
{
  Op op;
  const esp_partition_t *part;
  std::size_t offset;
  void *dst;
  const void *src;
  std::size_t len;
  TaskHandle_t waiter;
  esp_err_t result;
  std::atomic<bool> done;
};

StaticQueue_t s_queue_buf;
Request *s_queue_store[kQueueDepth];
QueueHandle_t s_queue = nullptr;                // written once by start() before s_running
std::atomic<bool> s_running{false};             // written once by start(); read by every wrapper
supervisor::Task s_wdt_task{};                  // written once by start() before the task runs
supervisor::RestartReason s_reason{};           // written once by start(); read by a timed-out caller
std::atomic<bool> s_refuse_logged{false};       // SRAM: exchange() is safe here

} // namespace
} // namespace flash_io

// The ESP-IDF functions the linker renames (-Wl,--wrap=, platformio_common.ini).
extern "C" {
esp_err_t __real_esp_partition_read(const esp_partition_t *part, size_t offset, void *dst, size_t len);
esp_err_t __real_esp_partition_read_raw(const esp_partition_t *part, size_t offset, void *dst, size_t len);
esp_err_t __real_esp_partition_write(const esp_partition_t *part, size_t offset, const void *src, size_t len);
esp_err_t __real_esp_partition_write_raw(const esp_partition_t *part, size_t offset, const void *src, size_t len);
esp_err_t __real_esp_partition_erase_range(const esp_partition_t *part, size_t offset, size_t len);
}

namespace flash_io
{
namespace
{

// Runs `r` with the ESP-IDF function of its op in the calling task.
esp_err_t run(const Request &r)
{
  switch (r.op)
  {
  case Op::Read:
    return __real_esp_partition_read(r.part, r.offset, r.dst, r.len);
  case Op::ReadRaw:
    return __real_esp_partition_read_raw(r.part, r.offset, r.dst, r.len);
  case Op::Write:
    return __real_esp_partition_write(r.part, r.offset, r.src, r.len);
  case Op::WriteRaw:
    return __real_esp_partition_write_raw(r.part, r.offset, r.src, r.len);
  case Op::Erase:
    return __real_esp_partition_erase_range(r.part, r.offset, r.len);
  }
  return ESP_ERR_INVALID_ARG;
}

// The task: takes one request per pass, runs it and wakes its caller; feeds every pass.  Never returns.
void task(void *)
{
  supervisor::register_task(s_wdt_task);
  for (;;)
  {
    supervisor::feed(s_wdt_task);
    Request *r = nullptr;
    if (xQueueReceive(s_queue, &r, pdMS_TO_TICKS(kIdleMs)) != pdTRUE)
    {
      continue;
    }
    r->result = run(*r);
    const TaskHandle_t waiter = r->waiter;
    r->done.store(true);
    xTaskNotifyGive(waiter);
  }
}

// The route of a call from the current context (lib/core/core_flash_route).
flash_route::Route route_here()
{
  if constexpr (!kProxy)
  {
    return flash_route::Route::Direct;
  }
  const bool isr = xPortInIsrContext() != 0;
  const flash_route::Context c{
      kProxy,
      esp_ptr_external_ram(reinterpret_cast<const void *>(esp_cpu_get_sp())),
      isr,
      !isr && (!xPortCanYield() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING),
      s_running.load(),
  };
  return flash_route::route(c);
}

// Posts `r` to the task and waits for its result.  The calling task's own notifications that arrive meanwhile are
// counted and given back afterwards, so its other waits lose none.  Past cfg::kFlashIoTimeoutMs the device restarts
// (the task may still write into `r`).
esp_err_t proxy(Request &r)
{
  r.waiter = xTaskGetCurrentTaskHandle();
  r.done.store(false);
  const TickType_t start = xTaskGetTickCount();
  const TickType_t limit = pdMS_TO_TICKS(cfg::kFlashIoTimeoutMs);
  Request *p = &r;
  uint32_t foreign = 0;
  if (xQueueSend(s_queue, &p, limit) == pdTRUE)
  {
    while (!r.done.load())
    {
      const TickType_t spent = xTaskGetTickCount() - start;
      if (spent >= limit)
      {
        break;
      }
      if (ulTaskNotifyTake(pdFALSE, limit - spent) != 0 && !r.done.load())
      {
        ++foreign;
      }
    }
  }
  for (; foreign > 0; --foreign)
  {
    xTaskNotifyGive(r.waiter);
  }
  if (!r.done.load())
  {
    LOGE(kTag, "flash request %u not done in %u ms, restarting", static_cast<unsigned>(r.op),
         static_cast<unsigned>(cfg::kFlashIoTimeoutMs));
    supervisor::restart_now(s_reason);
  }
  return r.result;
}

// Logs the first refused call once.
void refused()
{
  if (!s_refuse_logged.exchange(true))
  {
    LOGE(kTag, "flash call from a PSRAM stack refused (interrupt, critical section or no flash I/O task)");
  }
}

// Runs `r` by its route: direct, through the task, or refused.
esp_err_t dispatch(Request &r)
{
  switch (route_here())
  {
  case flash_route::Route::Direct:
    return run(r);
  case flash_route::Route::Proxy:
    return proxy(r);
  case flash_route::Route::Refuse:
    break;
  }
  refused();
  return ESP_ERR_INVALID_STATE;
}

} // namespace

// See flash_io.h.
bool start(supervisor::Task task_id, supervisor::RestartReason reason)
{
  if constexpr (!kProxy)
  {
    return true;
  }
  s_wdt_task = task_id;
  s_reason = reason;
  s_queue = xQueueCreateStatic(kQueueDepth, sizeof(Request *), reinterpret_cast<uint8_t *>(s_queue_store),
                               &s_queue_buf);
  if (!task_start::start(cfg::kTaskFlashIo, task, nullptr, nullptr))
  {
    LOGE(kTag, "task not started: flash calls from PSRAM stacks are refused");
    return false;
  }
  s_running.store(true);
  LOGI(kTag, "flash calls of PSRAM stacks go through the flash I/O task");
  return true;
}

} // namespace flash_io

// The wrappers the linker puts in place of the ESP-IDF functions (-Wl,--wrap=); contracts as ESP-IDF's.
extern "C" {

// esp_partition_read through its route.
esp_err_t __wrap_esp_partition_read(const esp_partition_t *part, size_t offset, void *dst, size_t len)
{
  flash_io::Request r{flash_io::Op::Read, part, offset, dst, nullptr, len, nullptr, ESP_FAIL, {false}};
  return flash_io::dispatch(r);
}

// esp_partition_read_raw through its route.
esp_err_t __wrap_esp_partition_read_raw(const esp_partition_t *part, size_t offset, void *dst, size_t len)
{
  flash_io::Request r{flash_io::Op::ReadRaw, part, offset, dst, nullptr, len, nullptr, ESP_FAIL, {false}};
  return flash_io::dispatch(r);
}

// esp_partition_write through its route.
esp_err_t __wrap_esp_partition_write(const esp_partition_t *part, size_t offset, const void *src, size_t len)
{
  flash_io::Request r{flash_io::Op::Write, part, offset, nullptr, src, len, nullptr, ESP_FAIL, {false}};
  return flash_io::dispatch(r);
}

// esp_partition_write_raw through its route.
esp_err_t __wrap_esp_partition_write_raw(const esp_partition_t *part, size_t offset, const void *src, size_t len)
{
  flash_io::Request r{flash_io::Op::WriteRaw, part, offset, nullptr, src, len, nullptr, ESP_FAIL, {false}};
  return flash_io::dispatch(r);
}

// esp_partition_erase_range through its route.
esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t *part, size_t offset, size_t len)
{
  flash_io::Request r{flash_io::Op::Erase, part, offset, nullptr, nullptr, len, nullptr, ESP_FAIL, {false}};
  return flash_io::dispatch(r);
}

} // extern "C"
