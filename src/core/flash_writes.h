#pragma once

// Flash write counter shared by the products (docs/contract.md section 22): every NVS commit or file write calls
// note() after it succeeded, the status reply shows the table with fill(), and a stall report asks last_write() which
// writer touched flash last.  Purpose: wear estimate per writer and matching writes with stalls (op. 2026-11-15).
//
// Threads: note(), fill() and last_write() from any task, never from an ISR.  The table (lib/core/core_flash_writes,
// about 320 B static) is held under a mutex taken with a short timeout (kNoteWaitMs); a writer is never blocked
// longer: when the mutex is busy the write is not counted and the "lost" counter grows instead (published by fill()).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace flash_writes
{

// Counts one successful write of `bytes` by `name` (string with static storage, free text of at most 15 characters,
// e.g. "settings"); now = millis().  Any task, not ISR.
void note(const char *name, std::size_t bytes);

// Writes {"total_bytes", "total_ops", "writers": [...], "full", "lost"} into `out` (a copy taken under the mutex, the
// JSON written outside it).  When the mutex stays busy only {"lost", "busy": true} is written.  Any task.
void fill(JsonObject out);

// Copies the name and time (millis()) of the last counted write; false when nothing was counted yet or the mutex
// stayed busy.  `name` points at the writer's static string.  Any task.
bool last_write(const char *&name, std::uint32_t &ms);

} // namespace flash_writes
