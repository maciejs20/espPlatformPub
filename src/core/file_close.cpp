// Checked close for temp + rename writes (core/file_close.h, Z-920).

#include "core/file_close.h"

namespace core_file
{

// Position after the last write = bytes written ("w" starts empty); the size is read back after the close.
bool close_checked(fs::FS &volume, fs::File &file, const char *path)
{
  if (!file)
  {
    return false;
  }
  const size_t written = file.position();
  file.close();
  fs::File back = volume.open(path, "r");
  if (!back)
  {
    return false;
  }
  const size_t size = back.size();
  back.close();
  return size == written;
}

} // namespace core_file
