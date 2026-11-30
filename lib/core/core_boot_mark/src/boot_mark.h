#pragma once

// Detection of an erased NVS (Z-870, op. 2026-10-28: a marker in another NVS namespace detects an erased NVS).
// The Arduino core (initArduino) erases the whole NVS partition when nvs_flash_init() fails, so a marker kept only in
// NVS cannot tell that from a first start.  A second marker lives on LittleFS: NVS marker missing while the file
// marker survives = NVS erased under existing files.  Both are written after every successful start.
//
// Pure logic, no shared state: any task.

#include <cstdint>

namespace boot_mark
{

// Outcome of the marker check at start.
enum class State : std::uint8_t
{
  FirstStart, // neither marker (new device, first start of a firmware with markers, or the whole flash erased)
  Normal,     // the NVS marker is present
  NvsErased,  // the NVS marker is gone while the LittleFS marker survived: settings and keys were erased
  Unknown,    // the NVS marker is gone and LittleFS is not mounted: cannot tell
};

// Classifies one start: `nvs_mark` / `fs_mark` = the markers were found; `fs_formatted` = LittleFS was formatted at
// this start (its marker is gone with it); `fs_mounted` = LittleFS is mounted.
State classify(bool nvs_mark, bool fs_mark, bool fs_formatted, bool fs_mounted);

// API name of `state`: "first_start", "normal", "nvs_erased", "unknown".
const char *state_name(State state);

// Polish text of `state` for the device System tab: "w porządku", "pierwszy start", "SKASOWANE przy starcie",
// "nieznany".
const char *state_text(State state);

// True when `free_entries` is below `warn_below` (NVS nearly full: a rewrite of the largest record may fail).
bool nvs_low(std::uint32_t free_entries, std::uint32_t warn_below);

} // namespace boot_mark
