// Atomic file replacement and temp file recovery (file_replace.h). No state; the caller serialises writers of a path.

#include "file_replace.h"

#include <cstdio>
#include <cstring>

namespace file_replace
{

namespace
{

// Writes "<path>.tmp" into `out`; false for nullptr, empty or too long a path.
bool temp_path(const char *path, char (&out)[kPathMax])
{
  if (path == nullptr || path[0] == '\0')
  {
    return false;
  }
  const int n = std::snprintf(out, sizeof out, "%s%s", path, kTempSuffix);
  return n > 0 && static_cast<std::size_t>(n) < sizeof out;
}

// Writes the data and flushes the stream; ferror() covers a failure the write count does not show.
bool write_all(std::FILE *f, const void *data, std::size_t len)
{
  if (len > 0 && std::fwrite(data, 1, len, f) != len)
  {
    return false;
  }
  return std::fflush(f) == 0 && std::ferror(f) == 0;
}

} // namespace

// Temp file, checked write and close, rename; each failure removes the temp file.
Result write_replace(const char *path, const void *data, std::size_t len)
{
  char tmp[kPathMax];
  if (!temp_path(path, tmp) || (data == nullptr && len > 0))
  {
    return Result::BadArgs;
  }
  std::FILE *f = std::fopen(tmp, "wb");
  if (f == nullptr)
  {
    return Result::Open;
  }
  const bool written = write_all(f, data, len);
  const bool closed = std::fclose(f) == 0;
  Result r = Result::Ok;
  if (!written)
  {
    r = Result::Write;
  }
  else if (!closed)
  {
    r = Result::Close;
  }
  else if (std::rename(tmp, path) != 0)
  {
    r = Result::Rename;
  }
  if (r != Result::Ok)
  {
    std::remove(tmp);
  }
  return r;
}

// Fixed names for the log.
const char *result_name(Result r)
{
  switch (r)
  {
  case Result::Ok: return "ok";
  case Result::BadArgs: return "bad args";
  case Result::Open: return "open";
  case Result::Write: return "write";
  case Result::Close: return "close";
  case Result::Rename: return "rename";
  }
  return "?";
}

// Probes the temp file by opening it for reading, then removes it.
Recovery recover_temp(const char *path)
{
  char tmp[kPathMax];
  if (!temp_path(path, tmp))
  {
    return Recovery::Failed;
  }
  std::FILE *f = std::fopen(tmp, "rb");
  if (f == nullptr)
  {
    return Recovery::None;
  }
  std::fclose(f);
  return std::remove(tmp) == 0 ? Recovery::Removed : Recovery::Failed;
}

} // namespace file_replace
