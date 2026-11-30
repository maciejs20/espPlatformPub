#pragma once

// Recovery decision of a LittleFS partition that does not mount (Z-870, op. 2026-10-28: user data is formatted only on
// confirmed corruption; any other mount error leaves the partition unmounted and degraded, with the fault shown).
//
// The esp_littlefs register call (format off) returns ESP_FAIL for every lfs_mount error (esp_littlefs.h: "if mount
// or format fails"), so a corrupt partition and one of a newer littlefs version (or no memory inside lfs) look alike.
// The flash content tells them apart: littlefs writes the superblock name "littlefs" into both metadata blocks 0 and
// 1 (littlefs SPEC.md, superblock entry).  A blank partition (first start) or one without that name (no littlefs
// there) is formatted; a partition carrying the name keeps its data.
//
// Pure logic, no shared state: any task.

#include <cstddef>
#include <cstdint>

namespace fs_recovery
{

// Result class of the register call, mapped from esp_err_t by the caller.
enum class RegisterResult : std::uint8_t
{
  Ok,           // mounted at the second attempt
  NoMem,        // ESP_ERR_NO_MEM
  InvalidState, // ESP_ERR_INVALID_STATE: already mounted, or the partition is encrypted
  NotFound,     // ESP_ERR_NOT_FOUND: no such partition
  Fail,         // ESP_FAIL: lfs_mount failed
  Other,        // any other code
};

// What the probe of the flash found, after a failed mount.
struct MountProbe
{
  RegisterResult result = RegisterResult::Fail;
  bool blocks_blank = false; // blocks 0 and 1 read fully erased (all 0xFF)
  bool magic_found = false;  // "littlefs" found in block 0 or block 1
  bool read_ok = true;       // the flash reads of the probe succeeded
};

// Why the storage stays unmounted (dashboard, /health/ready); None while mounted.
enum class Fault : std::uint8_t
{
  None,
  NoMemory,     // no memory for the file system objects
  InvalidState, // already registered, or an encrypted partition
  NotFound,     // no storage partition (wrong partition table) or a partition beyond the flash
  KeptData,     // mount failed on a partition with littlefs data (newer version, internal error): not formatted
  ReadFailed,   // the flash of the partition could not be read for the probe
  FormatFailed, // a blank or corrupt partition could not be formatted, or did not mount after the format
  Other,        // another register error
};

// Action after a failed mount.
enum class Action : std::uint8_t
{
  Format,   // blank (first start) or confirmed corrupt: format, then mount
  Retry,    // the register call mounted: unregister and mount through the Arduino layer again
  Degraded, // leave unmounted with the fault
};

// Decision of one probe.
struct Decision
{
  Action action = Action::Degraded;
  Fault fault = Fault::Other; // meaningful for Degraded
};

// Decides what to do with `probe`.
Decision decide(const MountProbe &probe);

// True when all `len` bytes of `data` are 0xFF (erased flash); true for len 0.
bool all_erased(const std::uint8_t *data, std::size_t len);

// True when the 8 bytes "littlefs" occur in `data` of `len` bytes.
bool has_magic(const std::uint8_t *data, std::size_t len);

// API name of `fault` ("none", "no_memory", "invalid_state", "not_found", "kept_data", "read_failed",
// "format_failed", "other").
const char *fault_name(Fault fault);

} // namespace fs_recovery
