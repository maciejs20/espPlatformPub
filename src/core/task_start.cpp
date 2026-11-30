// Task creation with the stack in PSRAM or internal RAM (task_start.h) and the stack list of the memory page.

#include "core/task_start.h"

#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <freertos/idf_additions.h>
#include <sdkconfig.h>

#include "app/platform_lists.h"
#include "bsp/board.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/psram.h"

namespace task_start
{
namespace
{

constexpr const char *kTag = "task";

// Name and configured stack of a task on the memory page, and whether the firmware of this board has the task at
// all: the product's list PLATFORM_KNOWN_STACKS (app/platform_lists.h).
struct Known
{
  const char *name;
  std::uint32_t bytes;
  bool built;
};
#define KNOWN_STACK(name, bytes, built) {name, bytes, built},
constexpr Known kKnown[] = {PLATFORM_KNOWN_STACKS(KNOWN_STACK)};
#undef KNOWN_STACK

// Core argument of the FreeRTOS calls: -1 in TaskSpec means no affinity.
BaseType_t core_of(const cfg::TaskSpec &spec)
{
  return spec.core < 0 ? tskNO_AFFINITY : static_cast<BaseType_t>(spec.core);
}

} // namespace

// PSRAM stack first when the spec asks for it (cfg::kPsramStacks of the board's placement); on failure (no PSRAM
// block) the internal stack, logged once per task, so the panel keeps working with less free internal RAM.  A board
// without PSRAM has no PSRAM path at all (no TaskSpec asks for one there, validate_stacks() rule 4): every stack is
// internal by design, without a warning.
bool start(const cfg::TaskSpec &spec, TaskFunction_t fn, void *arg, TaskHandle_t *handle)
{
  if constexpr (cfg::kPsramStacks)
  {
    if (spec.psram_stack)
    {
      if (xTaskCreatePinnedToCoreWithCaps(fn, spec.name, spec.stack_bytes, arg, spec.priority, handle, core_of(spec),
                                          psram::kCaps) == pdPASS)
      {
        return true;
      }
      LOGW(kTag, "%s: no PSRAM for the %u B stack, using internal RAM", spec.name,
           static_cast<unsigned>(spec.stack_bytes));
    }
  }
  if (xTaskCreatePinnedToCore(fn, spec.name, spec.stack_bytes, arg, spec.priority, handle, core_of(spec)) == pdPASS)
  {
    return true;
  }
  // Timed walk of the internal heap (heap_timing.h).
  static heap_timing::Site s_site{"task_start"};
  LOGE(kTag, "%s: task create failed, stack %u B, internal free %u B, largest %u B", spec.name,
       static_cast<unsigned>(spec.stack_bytes),
       static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
       static_cast<unsigned>(heap_timing::largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, s_site)));
  return false;
}

// Looks every known task of this board up by name (xTaskGetHandle walks the task lists, fine for a page request)
// and reads its stack start and high water mark (bytes in ESP-IDF); a task the board's firmware never creates is
// left out (Z-766).
std::size_t stacks(StackInfo *out, std::size_t max)
{
  std::size_t n = 0;
  for (const Known &k : kKnown)
  {
    if (!k.built)
    {
      continue;
    }
    if (n >= max)
    {
      break;
    }
    StackInfo &s = out[n++];
    s = StackInfo{};
    s.name = k.name;
    s.bytes = k.bytes;
    const TaskHandle_t h = xTaskGetHandle(k.name);
    if (h == nullptr)
    {
      continue;
    }
    s.running = true;
    s.min_free = static_cast<std::uint32_t>(uxTaskGetStackHighWaterMark(h));
    s.in_psram = esp_ptr_external_ram(pxTaskGetStackStart(h));
  }
  return n;
}

} // namespace task_start
