// Boot memory breakdown table (boot_steps.h): one row per step name and owner, first measurement kept.

#include "boot_steps.h"

#include <cstring>

namespace mem_registry
{

// Rejects a row without texts, keeps the first row of a name and owner, counts a row that finds the table full.
StepAdd BootSteps::add(const char *name, const char *owner, std::uint32_t free_before, std::uint32_t free_after,
                       std::uint32_t largest_after)
{
  if (name == nullptr || owner == nullptr)
  {
    return StepAdd::Invalid;
  }
  for (std::size_t i = 0; i < count_; ++i)
  {
    if (std::strcmp(steps_[i].name, name) == 0 && std::strcmp(steps_[i].owner, owner) == 0)
    {
      return StepAdd::Repeated;
    }
  }
  if (count_ >= kCap)
  {
    ++dropped_;
    return StepAdd::Full;
  }
  BootStep &row = steps_[count_++];
  row.name = name;
  row.owner = owner;
  row.taken = taken_bytes(free_before, free_after);
  row.free_after = free_after;
  row.largest_after = largest_after;
  return StepAdd::Added;
}

// Sum over the rows of `owner` (all rows for nullptr).
std::int32_t BootSteps::total(const char *owner) const
{
  std::int32_t sum = 0;
  for (std::size_t i = 0; i < count_; ++i)
  {
    if (owner == nullptr || std::strcmp(steps_[i].owner, owner) == 0)
    {
      sum += steps_[i].taken;
    }
  }
  return sum;
}

} // namespace mem_registry
