#pragma once

// Replaces a whole file so that a reader finds the old or the new content, never a mix or a short file: the data goes
// to "<path>.tmp", the temp file is flushed and closed with every result checked, and only then renamed over the
// target. A failure removes the temp file and leaves the target as it was. C stdio, so it runs on any VFS path (the
// LittleFS mount on the device, the host file system in native tests). The rename over an existing file is atomic on
// LittleFS and POSIX; FAT (FatFS VFS) refuses a rename onto an existing name, so this helper is not for FAT volumes.
//
// Threads: no state of its own; the caller serialises writers of one path (and holds whatever lock guards it).

#include <cstddef>

namespace file_replace
{

// Suffix of the temp file next to the target.
inline constexpr char kTempSuffix[] = ".tmp";
// Longest path (with the suffix and the NUL) the helpers accept.
inline constexpr std::size_t kPathMax = 128;

// Result of write_replace().
enum class Result : unsigned char
{
  Ok,       // the target holds the new data
  BadArgs,  // path nullptr, empty or too long, or data nullptr with len > 0
  Open,     // the temp file could not be created
  Write,    // a write or the flush failed (e.g. the volume is full)
  Close,    // the close reported an error (the last data may be lost)
  Rename,   // the temp file could not be renamed over the target
};

// Writes `len` bytes of `data` to `path` through the temp file as above. Any result but Ok leaves the target unchanged
// and no temp file behind (as far as remove() succeeds).
Result write_replace(const char *path, const void *data, std::size_t len);

// Name of a result for a log line: "ok", "bad args", "open", "write", "close", "rename"; "?" outside the enum.
const char *result_name(Result r);

// Result of recover_temp().
enum class Recovery : unsigned char
{
  None,    // no temp file of `path`
  Removed, // a leftover temp file was removed (an interrupted write; the target keeps its last complete content)
  Failed,  // a leftover temp file exists but could not be removed, or the path is unusable
};

// Removes a temp file of `path` left by a write that a restart or power loss interrupted. Such a file was never
// renamed, so its content may be short and is dropped; the target keeps the last complete write. Call it at start,
// before the first read of `path`.
Recovery recover_temp(const char *path);

} // namespace file_replace
