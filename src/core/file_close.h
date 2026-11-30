#pragma once

// Checked close of a file written for temp + rename (Z-920): Arduino's File::close() reports nothing, so a failed
// final flush would leave a short temporary file that the rename then puts over the good one.  The helper notes the
// bytes written, closes the file and compares the size the file system reports for it afterwards.
//
// Any task that owns the file; the caller holds whatever lock guards the path.

#include <FS.h>

#include <cstddef>

namespace core_file
{

// Closes `file` (written from the start, open for "w" at `path`) and returns true when the closed file at `path` has
// exactly the bytes written; false when `file` was not open, the reopen fails or the size differs.
bool close_checked(fs::FS &volume, fs::File &file, const char *path);

} // namespace core_file
