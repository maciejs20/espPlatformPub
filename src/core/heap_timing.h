#pragma once

// Timed heap walks (0.2.14, Z-507): every call that walks an ESP-IDF heap under the heap lock
// (heap_caps_get_largest_free_block, heap_caps_get_info, heap_caps_walk) goes through these wrappers, which measure
// its duration and log a new maximum per call site with the caller name and core, at debug level (op. 2026-11-01,
// routine maxima cluttered the log).  The aim is to confirm or reject
// the hypothesis that a long walk on core 0 holds off the LVGL/RGB work on core 1.
//
// Threads: any task, never from an interrupt (logging).  A Site belongs to one call site; its maximum is an atomic in
// internal RAM (load/store only), so two tasks sharing a site at worst log the same maximum twice.

#include <esp_heap_caps.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace heap_timing
{

// One call site: its name in the log and the longest walk seen so far [us].
struct Site
{
  const char *name;
  std::atomic<uint32_t> max_us{0};
};

// heap_caps_get_largest_free_block(caps), timed for `site`.
std::size_t largest_free_block(uint32_t caps, Site &site);

// heap_caps_walk(caps, walker, user), timed for `site`.
void walk(uint32_t caps, heap_caps_walker_cb_t walker, void *user, Site &site);

} // namespace heap_timing
