// The board start of the fixture: no RTC, nothing to bring up.  Any task.

#include "bsp/bsp.h"

namespace bsp
{

// See bsp.h.
Status status()
{
  return Status{};
}

// See bsp.h.
bool rtc_store_now()
{
  return false;
}

} // namespace bsp
