#pragma once

// Memory helpers of the project rule "PSRAM first" (project rules): work buffers, long-lived objects
// and JSON documents go to PSRAM; when PSRAM has no block they come from internal RAM with a log
// entry.  nullptr means no memory in either heap.  On a board without the psram feature (board::kPlacement,
// chosen at compile time) there is one path: every block from internal RAM, no PSRAM attempt and no warning.
// The only users of the PSRAM capability flags (scripts/build/check_targets.py): code elsewhere takes kCaps,
// kHeapCaps, try_allocate() or the figures of stats()/sizes().
//
// Threads: any task, never from an interrupt (the log entry and the memory registry lock may block).

#include <ArduinoJson.h>
#include <esp_heap_caps.h>

#include <cstddef>
#include <cstdint>
#include <memory>

#include "bsp/board.h"

namespace psram
{

// True on a board whose blocks go to PSRAM first (the psram feature of the board spec).
inline constexpr bool kEnabled = board::kPlacement.psram_first;
// Heap capabilities of a byte-addressable block of this board: PSRAM with the psram feature, internal RAM without.
inline constexpr std::uint32_t kCaps =
    kEnabled ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
// Capability that selects the PSRAM heap: FreeRTOS objects created in PSRAM (xQueueCreateWithCaps, only under
// `if constexpr (psram::kEnabled)`; a board without PSRAM creates them with the plain call) and the PSRAM figures of
// the memory page (zeros on a board without PSRAM).
inline constexpr std::uint32_t kHeapCaps = MALLOC_CAP_SPIRAM;

// Deleter of the blocks of this module (release(): heap_caps_free, listed blocks leave the memory page).
struct Free
{
  void operator()(void *p) const;
};

template <typename T>
using Array = std::unique_ptr<T[], Free>;

// Short-lived block (a request buffer, a JSON document): PSRAM first, internal RAM with one log
// entry for the whole run.  Returns nullptr without memory.
void *allocate(std::size_t bytes);
// Resizes a block of allocate() with the same rule.
void *reallocate(void *ptr, std::size_t bytes);

// A block from PSRAM only, for callers with their own internal-RAM rule (the Lua heap, the script reserve): nullptr
// when PSRAM has no block and always on a board without PSRAM (no heap call).  Freed with release() or heap_caps_free.
void *try_allocate(std::size_t bytes);
// Resizes a block in PSRAM only, with the same rule (nullptr leaves `ptr` as it was).
void *try_reallocate(void *ptr, std::size_t bytes);

// Long-lived block allocated once (a snapshot, a work buffer, a table) named `name` for the log:
// PSRAM first; when PSRAM has no block, internal RAM and a warning with the name and size.  Returns
// nullptr when neither heap has the block; the caller logs what is lost without it.  Not listed on the
// memory page: for blocks another table already reports (object_table items, I/O arrays).
void *allocate(std::size_t bytes, const char *name);

// The same as allocate(bytes, name), and the block is listed on the memory page (core/mem_registry) under
// `name` and owner module `owner` (the caller's log tag) until release() or the Array frees it.  Both texts
// must live for the whole run (string literals).
void *allocate(std::size_t bytes, const char *name, const char *owner);

// Frees a block of any allocate() of this module (heap_caps_free) and takes a listed block off the memory
// page; nullptr is ignored.  For C-style owners that cannot hold an Array.
void release(void *ptr);

// PSRAM heap figures at one moment (bytes): total heap size, free bytes, the lowest free since the start and the
// largest free block.
struct Stats
{
  std::size_t total = 0;
  std::size_t free = 0;
  std::size_t min_free = 0;
  std::size_t largest = 0;
};

// Current PSRAM heap figures; zeros when PSRAM did not start and always on a board without PSRAM.
Stats stats();

// Total, free and lowest free PSRAM bytes only (`largest` 0): constant-time reads without the heap walk of the
// largest block, for periodic callers on core 1 (Z-200).  Zeros on a board without PSRAM.
Stats sizes();

template <typename T>
// Array of `count` elements from allocate(bytes) (memory not initialised).
Array<T> make_array(std::size_t count)
{
  return Array<T>(static_cast<T *>(allocate(count * sizeof(T))));
}

// ArduinoJson allocator built on allocate/reallocate/heap_caps_free.  A static object.
ArduinoJson::Allocator *json();

} // namespace psram
