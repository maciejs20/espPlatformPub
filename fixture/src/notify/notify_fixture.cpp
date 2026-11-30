// The fixture's hooks of the fault notifier (notify/notify_product.h): no fault, UTC, the clock set once it passed
// 2020. Any task.

#include "notify/notify_product.h"

#include <sys/time.h>

namespace notify
{

namespace
{

// 2020-01-01 00:00 UTC: an earlier time is the unset clock of a fresh boot.
constexpr time_t kClockSetAfter = 1577836800;

} // namespace

// See notify/notify_product.h.
void collect(std::vector<Fault> &faults, bool &settled)
{
  faults.clear();
  settled = true;
}

// See notify/notify_product.h.
const char *zone_rule()
{
  return "UTC0";
}

// See notify/notify_product.h.
bool clock_set()
{
  timeval now{};
  gettimeofday(&now, nullptr);
  return now.tv_sec > kClockSetAfter;
}

} // namespace notify
