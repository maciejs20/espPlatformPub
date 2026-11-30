#pragma once

// Memory registry of the firmware (operator 2026-10-13, web page "Pamięć", GET /api/memory): which named
// blocks hold internal SRAM and PSRAM, by name and owner module.
// - Tracked blocks: psram::allocate(bytes, name, owner) reports each block it hands out and
//   psram::release() / psram::Free take it off again (lookup by address); nothing is logged per block.
// - Snapshot rows: set() / replace_owner() replace the values of a row for memory the owner measures itself
//   (LCD frame buffers, log ring, Lua heap with peak and limit, LVGL heap, object tables as count x item size).
// - copy() gives the HTTP handler a copy of every row and the counters.
// - image_sections(): addresses of the code (.flash.text) and constants (.flash.rodata) of the running image
//   from the linker symbols of the IDF 5.4 esp32s3 sections.ld, and whether the SDK copies them to PSRAM.
//
// The two tables (cfg::kMemRegistryEntries rows, cfg::kMemRegistryBlocks blocks) are allocated once by
// init() in PSRAM (internal RAM only when PSRAM has no block).
//
// Threads: init() from setup() before any other call (before the log, so it logs nothing itself); every other
// function from any task, never from an interrupt.  One mutex guards the tables, taken with
// cfg::kMemRegistryLockWaitMs; an update that cannot take it in time is dropped and counted (`missed`).  The
// mutex is a leaf: nothing else is locked or allocated while it is held, so callers may hold their own locks.
// Invariants: calls before init() or after a failed init() do nothing; a row is unique per (name, memory).

#include <cstddef>
#include <cstdint>

#include "mem_registry_model.h"

namespace mem_registry
{

// Counters of the registry for the page: blocks and rows lost to a full table (a snapshot row refused on every
// refresh counted once), updates lost to a lock timeout, blocks tracked now, snapshot rows left out now, and whether
// the tables are in PSRAM.
struct Counters
{
  std::uint32_t dropped = 0;
  std::uint32_t rows_left_out = 0;
  std::uint32_t missed = 0;
  std::uint32_t tracked = 0;
  bool ready = false;
  bool in_psram = false;
};

// Code and constants of the running image (linker addresses) and whether the SDK runs them from PSRAM.
struct ImageSections
{
  std::uintptr_t text_start = 0;
  std::uintptr_t text_end = 0;
  std::uintptr_t rodata_start = 0;
  std::uintptr_t rodata_end = 0;
  bool text_in_psram = false;
  bool rodata_in_psram = false;
};

// Creates the mutex and the tables (PSRAM first) and registers the tables themselves as a row.  Returns
// false when no memory was found: the registry then stays off.  A second call returns the first result.
bool init();

// Counts block `ptr` of `bytes` under `name` (owner module `owner`) in the memory kind its address is in.
void on_alloc(const void *ptr, std::size_t bytes, const char *name, const char *owner);

// Takes block `ptr` off its row; an untracked address (any short-lived block) is ignored.
void on_free(const void *ptr);

// Replaces the values of row (`name`, `mem`) owned by `owner`; zero bytes and count remove it.
void set(const char *name, const char *owner, Mem mem, const Usage &usage);

// Makes `rows` the complete set of snapshot rows of `owner` in one locked step (rows of a list whose members
// come and go, e.g. object tables after a script reload).
void replace_owner(const char *owner, const Row *rows, std::size_t n);

// Copies up to `max` rows into `out` and the counters into `counters`; returns the number of rows copied
// (0 when the lock was not taken in time or the registry is off).
std::size_t copy(Entry *out, std::size_t max, Counters &counters);

// Sections of the running image (constant for the run).
ImageSections image_sections();

} // namespace mem_registry
