// Timed heap walks (heap_timing.h): measures each wrapped walk with esp_timer and logs a new per-site maximum
// with the core the caller runs on, at debug level (op. 2026-11-01, routine maxima cluttered the log).

#include "core/heap_timing.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "core/log.h"

namespace heap_timing
{

namespace
{
constexpr const char *kTag = "heapwalk";

// Records the duration since `start_us` for `site`; logs it at debug level when it is the site's new maximum.
// Caller's task.
void note(Site &site, int64_t start_us)
{
  const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - start_us);
  if (us <= site.max_us.load(std::memory_order_relaxed))
  {
    return;
  }
  site.max_us.store(us, std::memory_order_relaxed);
  LOGD(kTag, "%s: new max %lu us (core %d)", site.name, static_cast<unsigned long>(us), xPortGetCoreID());
}
} // namespace

// Timed heap_caps_get_largest_free_block(); returns its result.
std::size_t largest_free_block(uint32_t caps, Site &site)
{
  const int64_t start = esp_timer_get_time();
  const std::size_t largest = heap_caps_get_largest_free_block(caps);
  note(site, start);
  return largest;
}

// Timed heap_caps_walk().
void walk(uint32_t caps, heap_caps_walker_cb_t walker, void *user, Site &site)
{
  const int64_t start = esp_timer_get_time();
  heap_caps_walk(caps, walker, user);
  note(site, start);
}

} // namespace heap_timing
