// Boot marker classification (boot_mark.h).

#include "boot_mark.h"

namespace boot_mark
{

// NVS marker wins; without it the file marker decides when the file system can be trusted.
State classify(bool nvs_mark, bool fs_mark, bool fs_formatted, bool fs_mounted)
{
  if (nvs_mark)
  {
    return State::Normal;
  }
  if (!fs_mounted)
  {
    return State::Unknown;
  }
  if (fs_mark && !fs_formatted)
  {
    return State::NvsErased;
  }
  return State::FirstStart;
}

// Names for /api/status config.boot_state.
const char *state_name(State state)
{
  switch (state)
  {
  case State::FirstStart: return "first_start";
  case State::Normal: return "normal";
  case State::NvsErased: return "nvs_erased";
  case State::Unknown: return "unknown";
  }
  return "unknown";
}

// Texts of the service screen.
const char *state_text(State state)
{
  switch (state)
  {
  case State::FirstStart: return "pierwszy start";
  case State::Normal: return "w porządku";
  case State::NvsErased: return "SKASOWANE przy starcie";
  case State::Unknown: return "nieznany";
  }
  return "nieznany";
}

// Strictly below the threshold.
bool nvs_low(std::uint32_t free_entries, std::uint32_t warn_below)
{
  return free_entries < warn_below;
}

} // namespace boot_mark
