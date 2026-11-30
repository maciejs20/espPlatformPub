// Internal memory figures of the web API (api_memory_figures.h): free, lowest free and largest free block of the
// internal heap, the thresholds of the board spec and the low states, one function for /api/status, /api/memory and
// /health/ready so the three answers carry the same keys on every board.

#include "web/api_memory_figures.h"

#include <esp_heap_caps.h>

#include "app/app_config.h"
#include "core/supervisor.h"

namespace web
{

// Reads the free and lowest free sizes now (O(1)), the largest block of the supervisor's periodic walk (Z-726: no
// heap walk under the heap lock per request) and the supervisor states.  httpd task.
void fill_internal_memory(JsonObject o)
{
  constexpr uint32_t kCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  o["internal_free"] = heap_caps_get_free_size(kCaps);
  o["internal_min_free"] = heap_caps_get_minimum_free_size(kCaps);
  o["internal_largest"] = supervisor::internal_largest_block();
  o["internal_free_limit"] = cfg::kMemThresholds.free_min;
  o["internal_largest_limit"] = cfg::kMemThresholds.block_min;
  o["stack_limit"] = cfg::kMemThresholds.stack_min;
  o["heap_low"] = supervisor::heap_low();
  o["stack_low"] = supervisor::stack_low();
}

} // namespace web
