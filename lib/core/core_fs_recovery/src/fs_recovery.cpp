// LittleFS mount recovery decision (fs_recovery.h).

#include "fs_recovery.h"

#include <cstring>

namespace fs_recovery
{
namespace
{
constexpr char kMagic[] = "littlefs";
constexpr std::size_t kMagicLen = sizeof kMagic - 1;

// Fault of a register error other than Fail and Ok.
Fault fault_of(RegisterResult r)
{
  switch (r)
  {
  case RegisterResult::NoMem: return Fault::NoMemory;
  case RegisterResult::InvalidState: return Fault::InvalidState;
  case RegisterResult::NotFound: return Fault::NotFound;
  default: return Fault::Other;
  }
}
} // namespace

// Fail: format only blank or name-less blocks; a failed probe read or the name present keeps the data.
Decision decide(const MountProbe &probe)
{
  if (probe.result == RegisterResult::Ok)
  {
    return {Action::Retry, Fault::None};
  }
  if (probe.result != RegisterResult::Fail)
  {
    return {Action::Degraded, fault_of(probe.result)};
  }
  if (!probe.read_ok)
  {
    return {Action::Degraded, Fault::ReadFailed};
  }
  if (probe.blocks_blank || !probe.magic_found)
  {
    return {Action::Format, Fault::None};
  }
  return {Action::Degraded, Fault::KeptData};
}

// Byte loop; a nullptr with len 0 counts as erased.
bool all_erased(const std::uint8_t *data, std::size_t len)
{
  for (std::size_t i = 0; i < len; ++i)
  {
    if (data[i] != 0xFF)
    {
      return false;
    }
  }
  return true;
}

// Plain search of the 8-byte name.
bool has_magic(const std::uint8_t *data, std::size_t len)
{
  if (data == nullptr || len < kMagicLen)
  {
    return false;
  }
  for (std::size_t i = 0; i + kMagicLen <= len; ++i)
  {
    if (std::memcmp(data + i, kMagic, kMagicLen) == 0)
    {
      return true;
    }
  }
  return false;
}

// Names for /api/status device.storage_fault.
const char *fault_name(Fault fault)
{
  switch (fault)
  {
  case Fault::None: return "none";
  case Fault::NoMemory: return "no_memory";
  case Fault::InvalidState: return "invalid_state";
  case Fault::NotFound: return "not_found";
  case Fault::KeptData: return "kept_data";
  case Fault::ReadFailed: return "read_failed";
  case Fault::FormatFailed: return "format_failed";
  case Fault::Other: return "other";
  }
  return "other";
}

} // namespace fs_recovery
