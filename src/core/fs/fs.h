#pragma once

// LittleFS on the `storage` partition, mounted once for the whole firmware (D-25).
// The file system is mounted in the VFS under /fs (since 0.9.24; the mount point is not stored anywhere).  Paths
// below are paths of the file system (Arduino LittleFS API, as LittleFS.open() takes them); the VFS path is
// "/fs" + path:
//   /a, /m             CLU volumes a: and m: (D-05), with /a/LOG.TXT (D-24),
//   /devices.json, /user-storage.txt   TF-Bus module list and Storage values,
//   /plugins           plugin configuration (/plugins/board.json, docs/clu-plugins.md 4.7).
// A /panel directory left by firmware before 0.1.203 (the withdrawn screen layout) is not read.
// When the partition cannot be mounted it is formatted only when it is blank or confirmed corrupt (Z-870,
// lib/core/core_fs_recovery): that erases every file above (not the project key, which is in NVS); every other mount
// error leaves it unmounted with fault().  formatted_at_boot() and fault() report it for the dashboard.
//
// init() only from setup(), before the CLU (Lua) and cluplug tasks start; usage_step() only from the app loop
// (loopTask); the other functions from any task (the mount state is written once by init()).
//
// Existence and size (Z-881): probe() asks stat(), which takes no file descriptor, and present() wraps it; every
// existence or size check of a CLU file goes through them, never through LittleFS.exists() or openNextFile(),
// which open the file and read a failed open (e.g. no free descriptor) as "missing" (lib/core/core_fs_probe).
// note_open_failure() counts an existing file that did not open and, the first time the descriptor table is full
// (EMFILE/ENFILE), logs the VFS descriptor table (esp_vfs_dump_fds); open_failures() reports the counts.
//
// Usage figure (Z-752): walking LittleFS for its used bytes reads every metadata block from flash (about 60 ms on
// the KC868-A8), and a web reply that did it held core 0 at the httpd priority for that long.  The figure is now
// walked by init() and then by usage_step() in the app loop (core 1, priority 1), only when a reader asked for it
// and the last walk is at least cfg::kFsUsageMaxAgeMs old (lib/core/fs_usage); readers get the cached figure and
// its age.

#include <dirent.h>

#include <cstddef>
#include <cstdint>

#include "fs_probe.h"
#include "fs_recovery.h"

namespace core_fs
{

// Mounts LittleFS (formatting a blank or corrupt partition) and creates /a, /m and /plugins.  Returns false when the
// storage stays unmounted (fault() names why).  A second
// call returns the first result.
bool init();

// True when LittleFS is mounted and ready.
bool is_mounted();

// Why the storage is not mounted (fs_recovery::Fault::None while mounted or before init()).  Any task.
fs_recovery::Fault fault();

// True when init() had to format the partition at this start (all files were lost).
bool formatted_at_boot();

// Label of the LittleFS partition in the partition table.
const char *partition_label();

// VFS mount point of LittleFS (prefix for POSIX calls such as stat()).  Any task.
const char *mount_point();

// Room for a VFS path: the mount point and a file system path of the CLU file store (kPathCap 96 of
// the product's clu/files/store_path.h) or of the plugin files.
inline constexpr std::size_t kVfsPathCap = 128;

// Writes the VFS path of the file system path `path` (mount point + `path`) into `out`; false when it does not fit
// or `path` is null.  Any task.
bool vfs_path(const char *path, char *out, std::size_t cap);

// What stat() says about the file system path `path`: its kind, the size of a regular file (0 otherwise), its last
// write time (st_mtime, 0 without it) and the errno of a failed stat().  Unreadable while the storage is not mounted
// or the path does not fit.  Takes no file descriptor.  Any task.
struct Probe
{
  fs_probe::Kind kind = fs_probe::Kind::Missing;
  std::uint32_t size = 0;
  int err = 0;
  std::int64_t mtime = 0;
};
Probe probe(const char *path);

// True unless stat() says `path` is missing (fs_probe::present: an Unreadable entry counts as present).  Any task.
bool present(const char *path);

// opendir() of the file system path `path` (no file descriptor is taken); nullptr when it is not a directory, the
// storage is not mounted or the path does not fit.  The caller closes it with closedir().  Any task.
DIR *open_dir(const char *path);

// An existing file `path` did not open, with errno `err`: counted; the first failure of an episode is logged (the
// episode ends with note_open_ok()); the first full descriptor table (EMFILE/ENFILE) since boot also logs the VFS
// descriptor table, one line per non-socket descriptor.  Any task.
void note_open_failure(const char *path, int err);

// A file opened: ends the failure episode of note_open_failure() (the next failure is logged again).  Any task.
void note_open_ok();

// Failed opens of existing files since boot (/api/status device.fs_open_failures, fs_fd_exhausted, fs_open_errno).
struct OpenFailures
{
  std::uint32_t failed = 0;       // every failed open counted by note_open_failure()
  std::uint32_t fd_exhausted = 0; // those with EMFILE or ENFILE
  int last_errno = 0;             // errno of the last one (0: none)
};
OpenFailures open_failures();

// Cached file system figure of the memory page.
struct Usage
{
  std::uint64_t total = 0; // partition bytes the file system manages
  std::uint64_t used = 0;  // used bytes at the last walk
  std::uint32_t age_s = 0; // whole seconds since that walk
};

// Copies the cached figure into `out` and marks it as asked for (the app loop walks again once it is old).  false
// when the file system is not mounted, no walk has filled the figure yet or the cache lock timed out.  Any task.
bool usage(Usage &out);

// Walks the file system again when the cached figure is missing or asked for and old (fs_usage::refresh_due).
// `now_ms` = millis().  App loop (loopTask) only; the caller marks the supervisor stage.
void usage_step(std::uint32_t now_ms);

} // namespace core_fs
