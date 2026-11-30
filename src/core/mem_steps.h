#pragma once

// Boot memory breakdown (Z-515): the internal RAM each named start step takes (lib/core/mem_registry boot_steps.h),
// measured as the free internal heap before and after the step.  One row per step name and owner (the first
// measurement stays, so a step that runs again later is not counted twice).  GET /api/memory lists the rows
// (`boot_steps`, with the largest free internal block after each step on every board).  The figures are of the whole
// internal heap: an allocation of another task during a step counts in that step.  On a board without PSRAM
// (board::kPlacement.log_boot_steps) every new row is also logged once, with the internal free bytes and the largest
// free block after the step; a board with PSRAM logs nothing here.
//
// Threads: init() from setup() first (before the log; it allocates nothing); begin()/end() from any task,
// never from an interrupt.  One mutex guards the table, taken with cfg::kMemRegistryLockWaitMs; a row that cannot
// take it in time is dropped (counted with the full-table drops).  Nothing else is locked or allocated while it is
// held.

#include <cstddef>
#include <cstdint>

#include "boot_steps.h"

namespace mem_steps
{

// Creates the mutex.
void init();

// Free internal RAM now: the start mark of a step.
std::uint32_t begin();

// Records step `name` of `owner` (string literals) that began at `free_before` (from begin()); logs a new row on a
// board without PSRAM.
void end(const char *name, const char *owner, std::uint32_t free_before);

// Copies up to `cap` rows into `out` and the rows lost to a full table or a lock timeout into `dropped`; returns the
// rows copied (0 when the lock was not taken in time).
std::size_t copy(mem_registry::BootStep *out, std::size_t cap, std::uint32_t &dropped);

} // namespace mem_steps
