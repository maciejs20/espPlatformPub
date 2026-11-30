// stat() classification and the read error retry (fs_probe.h).

#include "fs_probe.h"

#include <ms_clock.h>

#include <cerrno>
#include <cstring>

namespace fs_probe
{

// ENOENT and ENOTDIR say the entry does not exist; every other errno leaves its existence unknown.
Kind classify_error(int err)
{
  return err == ENOENT || err == ENOTDIR ? Kind::Missing : Kind::Unreadable;
}

// A directory, a regular file, or (a device or other node, which the store never holds) Unreadable.
Kind classify_mode(bool is_regular, bool is_dir)
{
  if (is_dir)
  {
    return Kind::Dir;
  }
  return is_regular ? Kind::File : Kind::Unreadable;
}

// Only a missing entry counts as absent for the CLU decisions.
bool present(Kind kind)
{
  return kind != Kind::Missing;
}

// EMFILE: the process table is full; ENFILE: the system table is full (newlib/VFS may report either).
FileRead open_outcome(bool is_present, bool opened)
{
  if (!is_present)
  {
    return FileRead::Missing;
  }
  return opened ? FileRead::Ok : FileRead::Failed;
}

// See fs_probe.h.
bool fd_exhausted(int err)
{
  return err == EMFILE || err == ENFILE;
}

// "." and ".." only; names that merely start with a dot are real entries.
bool dot_entry(const char *name)
{
  return name != nullptr && name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

// "(socket)" opens the lines of the lwIP descriptor range.
bool fd_dump_line_is_socket(const char *line)
{
  return line != nullptr && std::strncmp(line, "(socket)", 8) == 0;
}

// Descriptor lines start with the bracketed VFS prefix.
bool fd_dump_line_is_entry(const char *line)
{
  return line != nullptr && line[0] == '(';
}

// A load that is not the retry starts a new episode (one retry allowed again); either kind disarms a pending retry.
void ReadRetry::on_load_start(bool is_retry)
{
  if (!is_retry)
  {
    used_ = false;
  }
  armed_ = false;
}

// Arms the retry once per episode.
bool ReadRetry::on_read_error(std::uint32_t now_ms, std::uint32_t delay_ms)
{
  if (used_)
  {
    return false;
  }
  used_ = true;
  armed_ = true;
  at_ms_ = now_ms + delay_ms;
  return true;
}

// Due when armed and `now_ms` reached the armed time (signed difference: valid across the 32-bit wrap).
bool ReadRetry::due(std::uint32_t now_ms) const
{
  return armed_ && ms_clock::reached(now_ms, at_ms_);
}

// Short chunk with bytes of the file still expected.
bool read_cut_short(std::size_t asked, std::size_t got, std::size_t consumed, std::size_t size)
{
  return got < asked && consumed < size;
}

// Counts up to the limit; only a Failed read below the limit asks for another one.
bool ReadAttempts::retry_after(FileRead result)
{
  if (made_ < max_)
  {
    ++made_;
  }
  return result == FileRead::Failed && made_ < max_;
}

} // namespace fs_probe
