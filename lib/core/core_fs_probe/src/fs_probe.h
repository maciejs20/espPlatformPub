#pragma once

// Existence and size of a stored file without opening it (Z-881).  Arduino LittleFS.exists() and openNextFile() open
// the file with fopen (framework libraries/FS/src/vfs_api.cpp:104-116, 274-280, 441-470), so a failed open - no free
// descriptor (only 16 VFS fds are left for files next to 48 lwIP sockets) or any other error - read as "missing" and
// the CLU decisions on a missing a:\MAIN.LUA or a:\CONFIG.TXT could act on a file that exists.  The firmware asks
// stat() instead (no descriptor) and this library turns its result into a kind: only ENOENT and ENOTDIR mean the file
// is missing; any other error is Unreadable, on which no CLU decision acts.
//
// Pure logic: the functions are stateless (any task); a ReadRetry object belongs to one task (the CLU (Lua) task).

#include <cstddef>
#include <cstdint>

namespace fs_probe
{

// What stat() said about a path.
enum class Kind : std::uint8_t
{
  Missing,    // no such entry (ENOENT, or a path component is not a directory: ENOTDIR)
  File,       // a regular file
  Dir,        // a directory
  Unreadable, // stat() failed for another reason (I/O error, no memory, unmounted, ...): existence unknown
};

// Kind of a failed stat() from its errno.
Kind classify_error(int err);

// Kind of a successful stat(): Dir for a directory, File for a regular file, Unreadable for anything else.
Kind classify_mode(bool is_regular, bool is_dir);

// True when the CLU file decisions must treat `kind` as present: everything except Missing (an Unreadable file is
// never renamed, overwritten or reported as missing).
bool present(Kind kind);

// Result of reading a stored file: `Failed` (the file exists, the open or the read failed) is never "no file", so
// nothing built on an empty read may replace the stored data (Z-891).
enum class FileRead : std::uint8_t
{
  Ok,      // the file was read
  Missing, // no such file
  Failed,  // the file exists but could not be opened or read
};

// Result of an open attempt: Missing when the file is not `is_present`, else Ok when `opened`, else Failed.
FileRead open_outcome(bool is_present, bool opened);

// True for errno values of a full descriptor table (EMFILE per process, ENFILE system-wide).
bool fd_exhausted(int err);

// True for the "." and ".." entries a readdir() may return (a directory walk skips them: they would recurse).
bool dot_entry(const char *name);

// Lines of esp_vfs_dump_fds() (ESP-IDF 5.5.4 components/vfs/vfs.c): a header of "-----" and "<VFS Path Prefix>..."
// lines, then one "(<prefix>) - 0x<fd> -> 0x<local fd>" line per used descriptor, "(socket)" for the lwIP range.
// True for a descriptor line of the lwIP socket range.
bool fd_dump_line_is_socket(const char *line);

// True for a descriptor line (starts with "("), socket or not; false for the header and empty lines.
bool fd_dump_line_is_entry(const char *line);

// One delayed load retry after a project load failed on a file read error (Z-881, a panel addition, docs/odstepstwa.md
// A-128): the first such failure of a load episode arms one retry `delay_ms` later; a failure of the retry itself
// arms nothing (the panel stays in emergency mode with cause read_error until the next load).  A load that was not
// started by the retry begins a new episode.
class ReadRetry
{
public:
  // A load starts; `is_retry` = it is the armed retry being run.  Disarms a pending retry.
  void on_load_start(bool is_retry);

  // The load failed on a read error at `now_ms`; true when the retry was armed (first failure of the episode).
  bool on_read_error(std::uint32_t now_ms, std::uint32_t delay_ms);

  // True while the armed retry is due at `now_ms` (wrap-safe); it stays armed until on_load_start() of the retry.
  bool due(std::uint32_t now_ms) const;

  // True while a retry is armed.
  bool armed() const
  {
    return armed_;
  }

private:
  std::uint32_t at_ms_ = 0;
  bool armed_ = false;
  bool used_ = false;
};

// True when a chunk read of a file of `size` bytes stopped early: `got` < `asked` with `consumed` bytes (this chunk
// included) still short of `size`.  A read asked to go past the end of the file is the caller's content problem, not
// a failed read (Z-891).
bool read_cut_short(std::size_t asked, std::size_t got, std::size_t consumed, std::size_t size);

// Bounded attempts at reading one stored file while the read result is FileRead::Failed (Z-891, a panel addition,
// docs/odstepstwa.md A-128).  The caller reads, asks retry_after() and on true waits before the next read; the wait
// itself stays with the caller.
class ReadAttempts
{
public:
  // `max_attempts` counts every read, the first included.
  explicit ReadAttempts(std::uint8_t max_attempts) : max_(max_attempts)
  {
  }

  // Forgets the attempts made so far.
  void reset()
  {
    made_ = 0;
  }

  // Counts one finished read; true when it Failed and another attempt is left.  Ok and Missing never retry.
  bool retry_after(FileRead result);

  // Reads counted since the start or the last reset, never above the limit.
  std::uint8_t made() const
  {
    return made_;
  }

private:
  std::uint8_t max_;
  std::uint8_t made_ = 0;
};

} // namespace fs_probe
