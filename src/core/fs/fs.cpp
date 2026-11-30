// LittleFS mount service (D-25): mounts the `storage` partition under /fs once, formats it only when it is blank
// or confirmed corrupt (Z-870), creates the CLU and plugin directories and remembers the outcome.  A partition that
// ends beyond the usable flash (image for a larger chip, board_status) is not mounted.  init() from setup(), the
// getters from any task.  Keeps the usage figure of the memory page, walked by init() and usage_step() in the app
// loop and read from the cache by any task (Z-752, fs.h).

#include "core/fs/fs.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_littlefs.h>
#include <esp_partition.h>
#include <esp_vfs.h>
#include <sys/stat.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/board_status.h"
#include "core/flash_writes.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "fs_recovery.h"
#include "fs_usage.h"

namespace core_fs
{
namespace
{
constexpr const char *kTag = "fs";

// VFS mount point and partition label (D-25).
constexpr const char *kMountPoint = "/fs";
constexpr const char *kPartition = "storage";

// Written once by init() in setup(), read by any task afterwards.
std::atomic<bool> s_mounted{false};
std::atomic<bool> s_formatted{false};

// Cached usage figure (Z-752): written by the walk in loopTask (init(), usage_step()), read by any task (httpd);
// every field under s_usage_mutex.  `state.requested` is set by the readers and cleared by the walk.
struct UsageCache
{
  fs_usage::CacheState state;
  std::uint64_t total = 0;
  std::uint64_t used = 0;
};
UsageCache s_usage;
StaticSemaphore_t s_usage_mutex_buf;
SemaphoreHandle_t s_usage_mutex = nullptr;

// Failed opens of existing files (Z-881): any task writes, the httpd task reads (SRAM atomics, fetch_add allowed).
// `s_open_logged` = the failure of the current episode is logged (cleared by note_open_ok()); `s_fds_dumped` = the
// VFS table was logged at this boot.
std::atomic<std::uint32_t> s_open_failed{0};
std::atomic<std::uint32_t> s_fd_exhausted{0};
std::atomic<int> s_open_errno{0};
std::atomic<bool> s_open_logged{false};
std::atomic<bool> s_fds_dumped{false};

// Why the storage is not mounted (fs_recovery::Fault), written once by init(), read by any task.
std::atomic<std::uint8_t> s_fault{static_cast<std::uint8_t>(fs_recovery::Fault::None)};

// Flash probe chunk: block 0 and 1 are read in pieces of this size (stack), the name is looked for in the first one.
constexpr std::size_t kProbeChunk = 256;
// littlefs block size of esp_littlefs (the flash sector).
constexpr std::size_t kLfsBlock = 4096;

// Records `fault` for fault() (init() runs once; the caller logs).
void set_fault(fs_recovery::Fault fault)
{
  s_fault.store(static_cast<std::uint8_t>(fault), std::memory_order_release);
}

// Maps the esp_littlefs register result to the decision's class (esp_littlefs.h return list).
fs_recovery::RegisterResult register_class(esp_err_t err)
{
  switch (err)
  {
  case ESP_OK: return fs_recovery::RegisterResult::Ok;
  case ESP_ERR_NO_MEM: return fs_recovery::RegisterResult::NoMem;
  case ESP_ERR_INVALID_STATE: return fs_recovery::RegisterResult::InvalidState;
  case ESP_ERR_NOT_FOUND: return fs_recovery::RegisterResult::NotFound;
  case ESP_FAIL: return fs_recovery::RegisterResult::Fail;
  default: return fs_recovery::RegisterResult::Other;
  }
}

// Reads blocks 0 and 1 of `part` in chunks: blank when every byte is erased, magic when the littlefs name is in the
// first chunk of either block.  read_ok false on a read error.
void probe_blocks(const esp_partition_t *part, fs_recovery::MountProbe &probe)
{
  probe.blocks_blank = true;
  probe.magic_found = false;
  std::uint8_t buf[kProbeChunk];
  for (std::size_t off = 0; off < 2 * kLfsBlock && off + kProbeChunk <= part->size; off += kProbeChunk)
  {
    const esp_err_t err = esp_partition_read(part, off, buf, sizeof buf);
    if (err != ESP_OK)
    {
      LOGE(kTag, "storage probe read at %u failed: %s", static_cast<unsigned>(off), esp_err_to_name(err));
      probe.read_ok = false;
      return;
    }
    probe.blocks_blank = probe.blocks_blank && fs_recovery::all_erased(buf, sizeof buf);
    if (off % kLfsBlock == 0 && fs_recovery::has_magic(buf, sizeof buf))
    {
      probe.magic_found = true;
    }
  }
}

// Formats `kPartition` (esp_littlefs directly, not LittleFS.begin(true): the Arduino format takes the core 0 idle
// task off the task watchdog while its idle hook keeps feeding, "task not found" on every idle pass, first KC868-A8
// boot 0.3.32) and mounts it.  The caller (loopTask, the app task) is fed before and after.
bool format_and_mount()
{
  LOGE(kTag, "storage blank or corrupt, formatting (all files lost)");
  supervisor::feed(supervisor::Task::App);
  const esp_err_t err = esp_littlefs_format(kPartition);
  supervisor::feed(supervisor::Task::App);
  if (err != ESP_OK)
  {
    LOGE(kTag, "LittleFS format failed: %s", esp_err_to_name(err));
    return false;
  }
  // An erase of the whole partition, no data: counted as one operation of 0 bytes.
  flash_writes::note("fs_format", 0);
  if (!LittleFS.begin(false, kMountPoint, cfg::kFsMaxOpenFiles, kPartition))
  {
    LOGE(kTag, "LittleFS unavailable after format");
    return false;
  }
  s_formatted.store(true, std::memory_order_release);
  return true;
}

// After a failed LittleFS.begin(): registers once more with format off to learn the error class, probes the flash
// and applies fs_recovery::decide.  true when mounted.
bool recover(const esp_partition_t *part)
{
  esp_vfs_littlefs_conf_t conf{};
  conf.base_path = kMountPoint;
  conf.partition_label = kPartition;
  conf.format_if_mount_failed = false;
  const esp_err_t err = esp_vfs_littlefs_register(&conf);
  fs_recovery::MountProbe probe;
  probe.result = register_class(err);
  if (err == ESP_OK)
  {
    esp_vfs_littlefs_unregister(kPartition);
  }
  else if (err == ESP_FAIL)
  {
    probe_blocks(part, probe);
  }
  const fs_recovery::Decision d = fs_recovery::decide(probe);
  if (d.action == fs_recovery::Action::Retry &&
      LittleFS.begin(false, kMountPoint, cfg::kFsMaxOpenFiles, kPartition))
  {
    return true;
  }
  if (d.action == fs_recovery::Action::Format)
  {
    if (format_and_mount())
    {
      return true;
    }
    set_fault(fs_recovery::Fault::FormatFailed);
    return false;
  }
  const fs_recovery::Fault fault = d.action == fs_recovery::Action::Retry ? fs_recovery::Fault::Other : d.fault;
  LOGE(kTag, "LittleFS mount failed (%s, %s), storage left unmounted, files kept", esp_err_to_name(err),
       fs_recovery::fault_name(fault));
  set_fault(fault);
  return false;
}

// Walks the file system (LittleFS locks it for each call) outside the cache lock, then stores the figure with the
// clock `now_ms`.  loopTask only.
void walk_usage(std::uint32_t now_ms)
{
  const std::uint64_t total = LittleFS.totalBytes();
  const std::uint64_t used = LittleFS.usedBytes();
  rtos::MutexLock lock(s_usage_mutex, pdMS_TO_TICKS(cfg::kFsUsageLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_usage.total = total;
  s_usage.used = used;
  s_usage.state.have = true;
  s_usage.state.requested = false;
  s_usage.state.walked_ms = now_ms;
}
} // namespace

// Mounts without formatting first; a failed mount formats only a blank or confirmed corrupt partition (Z-870,
// fs_recovery::decide); any other failure leaves it unmounted with the fault for the dashboard.  The watchdog is fed
// by the calling app task before and after the format.  loopTask (setup) only.
bool init()
{
  if (s_mounted.load(std::memory_order_acquire))
  {
    return true;
  }
  // A partition beyond the chip would be formatted into flash that does not exist: not mounted at all.
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartition);
  if (part == nullptr || !board_status::partition_usable(part))
  {
    LOGE(kTag, "partition %s missing or beyond the flash, LittleFS not mounted", kPartition);
    set_fault(fs_recovery::Fault::NotFound);
    return false;
  }
  if (!LittleFS.begin(false, kMountPoint, cfg::kFsMaxOpenFiles, kPartition) && !recover(part))
  {
    return false;
  }
  // The product's directories; mkdir of an existing directory is harmless.
  for (const char *dir : cfg::kFsDirs)
  {
    LittleFS.mkdir(dir);
  }
  // The cache lock before the mount flag: a reader that sees the mount finds the lock.
  s_usage_mutex = xSemaphoreCreateMutexStatic(&s_usage_mutex_buf);
  s_mounted.store(true, std::memory_order_release);
  walk_usage(millis());
  LOGI(kTag, "LittleFS ready");
  return true;
}

// Mount state for the other modules.
bool is_mounted()
{
  return s_mounted.load(std::memory_order_acquire);
}

// Why the storage is not mounted (None while mounted).
fs_recovery::Fault fault()
{
  return static_cast<fs_recovery::Fault>(s_fault.load(std::memory_order_acquire));
}

// Whether this start formatted the partition.
bool formatted_at_boot()
{
  return s_formatted.load(std::memory_order_acquire);
}

// The partition init() mounts.
const char *partition_label()
{
  return kPartition;
}

// The VFS prefix init() mounts LittleFS at.
const char *mount_point()
{
  return kMountPoint;
}

// Mount point + `path`; false when it does not fit.
bool vfs_path(const char *path, char *out, std::size_t cap)
{
  if (path == nullptr || out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "%s%s", kMountPoint, path);
  return n > 0 && static_cast<std::size_t>(n) < cap;
}

// stat() of the VFS path; Unreadable while unmounted or for a path that does not fit (existence unknown).
Probe probe(const char *path)
{
  Probe out;
  char full[kVfsPathCap];
  if (!is_mounted() || !vfs_path(path, full, sizeof full))
  {
    out.kind = fs_probe::Kind::Unreadable;
    return out;
  }
  struct stat st;
  if (stat(full, &st) != 0)
  {
    out.err = errno;
    out.kind = fs_probe::classify_error(out.err);
    return out;
  }
  out.kind = fs_probe::classify_mode(S_ISREG(st.st_mode), S_ISDIR(st.st_mode));
  out.size = out.kind == fs_probe::Kind::File ? static_cast<std::uint32_t>(st.st_size) : 0;
  out.mtime = static_cast<std::int64_t>(st.st_mtime);
  return out;
}

// Everything but Missing counts as present.
bool present(const char *path)
{
  return fs_probe::present(probe(path).kind);
}

// opendir() of the VFS path (esp_littlefs keeps the directory state in the heap, no descriptor).
DIR *open_dir(const char *path)
{
  char full[kVfsPathCap];
  if (!is_mounted() || !vfs_path(path, full, sizeof full))
  {
    return nullptr;
  }
  return opendir(full);
}

namespace
{

// Logs the VFS descriptor table through a memory stream (fmemopen takes no VFS descriptor, so it works while the
// table is full): one line per non-socket descriptor and the count of socket lines.  Buffer per call (PSRAM first).
void dump_fds()
{
  psram::Array<char> buf(static_cast<char *>(psram::allocate(cfg::kFsFdDumpBytes, "fd_dump", kTag)));
  if (!buf)
  {
    LOGW(kTag, "fd table not logged: no memory");
    return;
  }
  std::memset(buf.get(), 0, cfg::kFsFdDumpBytes);
  FILE *stream = fmemopen(buf.get(), cfg::kFsFdDumpBytes - 1, "w");
  if (stream == nullptr)
  {
    LOGW(kTag, "fd table not logged: fmemopen errno %d", errno);
    return;
  }
  esp_vfs_dump_fds(stream);
  std::fclose(stream);
  unsigned sockets = 0;
  char *line = buf.get();
  while (*line != '\0')
  {
    char *end = std::strchr(line, '\n');
    if (end != nullptr)
    {
      *end = '\0';
    }
    if (fs_probe::fd_dump_line_is_socket(line))
    {
      ++sockets;
    }
    else if (fs_probe::fd_dump_line_is_entry(line))
    {
      LOGW(kTag, "fd %s", line);
    }
    if (end == nullptr)
    {
      break;
    }
    line = end + 1;
  }
  LOGW(kTag, "fd table: %u socket entries", sockets);
}

} // namespace

// Counts, logs once per episode, and logs the descriptor table at the first EMFILE/ENFILE of the boot.
void note_open_failure(const char *path, int err)
{
  s_open_failed.fetch_add(1, std::memory_order_relaxed);
  s_open_errno.store(err, std::memory_order_relaxed);
  const bool exhausted = fs_probe::fd_exhausted(err);
  if (exhausted)
  {
    s_fd_exhausted.fetch_add(1, std::memory_order_relaxed);
  }
  if (!s_open_logged.exchange(true))
  {
    LOGE(kTag, "open %s failed (errno %d)", path != nullptr ? path : "?", err);
  }
  if (exhausted && !s_fds_dumped.exchange(true))
  {
    dump_fds();
  }
}

// A successful open ends the episode; only a store when a failure was logged (common path: one relaxed load).
void note_open_ok()
{
  if (s_open_logged.load(std::memory_order_relaxed))
  {
    s_open_logged.store(false, std::memory_order_relaxed);
  }
}

// The counts for /api/status.
OpenFailures open_failures()
{
  OpenFailures out;
  out.failed = s_open_failed.load(std::memory_order_relaxed);
  out.fd_exhausted = s_fd_exhausted.load(std::memory_order_relaxed);
  out.last_errno = s_open_errno.load(std::memory_order_relaxed);
  return out;
}

// The cached figure with its age; the request mark makes the next due walk happen (fs_usage::refresh_due).
bool usage(Usage &out)
{
  out = Usage{};
  if (!is_mounted())
  {
    return false;
  }
  rtos::MutexLock lock(s_usage_mutex, pdMS_TO_TICKS(cfg::kFsUsageLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  s_usage.state.requested = true;
  if (!s_usage.state.have)
  {
    return false;
  }
  out.total = s_usage.total;
  out.used = s_usage.used;
  out.age_s = fs_usage::age_s(s_usage.state, static_cast<std::uint32_t>(millis()));
  return true;
}

// Decides under the cache lock, walks outside it (a reader never waits for the walk).
void usage_step(std::uint32_t now_ms)
{
  if (!is_mounted())
  {
    return;
  }
  bool due = false;
  {
    rtos::MutexLock lock(s_usage_mutex, pdMS_TO_TICKS(cfg::kFsUsageLockWaitMs));
    if (!lock.locked())
    {
      return;
    }
    due = fs_usage::refresh_due(s_usage.state, now_ms, cfg::kFsUsageMaxAgeMs);
  }
  if (due)
  {
    walk_usage(now_ms);
  }
}

} // namespace core_fs
