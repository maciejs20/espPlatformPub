// Clock decisions (core_clock.h): the time source name tables, the RTC store log rule and the order of the
// start restore from the board RTC.

#include "core_clock.h"

#include <cstddef>

namespace core_clock
{

namespace
{

// API names of TimeSource, in enum order (`/api/status` time.source, docs/api.md).
constexpr const char *kNames[] = { "none", "rtc", "ntp", "set", "kept" };
// Polish self-test names of TimeSource, in enum order.
constexpr const char *kLabels[] = { "brak", "zegar RTC", "NTP", "SetDateTime", "zachowany po restarcie" };
constexpr std::size_t kSourceCount = sizeof kNames / sizeof kNames[0];
static_assert(kSourceCount == static_cast<std::size_t>(TimeSource::Kept) + 1, "kNames must name every TimeSource");
static_assert(sizeof kLabels / sizeof kLabels[0] == kSourceCount, "kLabels must name every TimeSource");

// Index of `s` in the name tables; 0 (None) for a value outside the enum.
std::size_t source_index(TimeSource s)
{
  const auto i = static_cast<std::size_t>(s);
  return i < kSourceCount ? i : 0;
}

} // namespace

// See core_clock.h.
const char *time_source_name(TimeSource s)
{
  return kNames[source_index(s)];
}

// See core_clock.h.
const char *time_source_label(TimeSource s)
{
  return kLabels[source_index(s)];
}

// See core_clock.h.
TimeSource start_source(bool rtc_restored, int64_t now)
{
  if (rtc_restored)
  {
    return TimeSource::Rtc;
  }
  return now >= kMinValidEpoch ? TimeSource::Kept : TimeSource::None;
}

// See core_clock.h.
uint32_t api_epoch(int64_t now)
{
  constexpr int64_t kMaxEpoch = INT64_C(0xFFFFFFFF);
  return now >= kMinValidEpoch && now <= kMaxEpoch ? static_cast<uint32_t>(now) : 0U;
}

// See core_clock.h.
LogClock log_clock(int64_t sec, int32_t usec, uint32_t now_ms)
{
  const uint32_t epoch = api_epoch(sec);
  if (epoch == 0U || usec < 0 || usec > 999999)
  {
    return { 0U, now_ms };
  }
  // Unsigned subtraction keeps the millis() wrap (49.7 days) consistent with the entry stamps.
  return { epoch, now_ms - static_cast<uint32_t>(usec / 1000) };
}

// See core_clock.h.
SyncStep sync_step(bool sntp_started)
{
  return sntp_started ? SyncStep::Restart : SyncStep::Start;
}

// See core_clock.h.
RtcState state_after_restore(RestoreOutcome o)
{
  switch (o)
  {
  case RestoreOutcome::Restored:
  case RestoreOutcome::SetFailed:
    return { true, true };
  case RestoreOutcome::Untrusted:
  case RestoreOutcome::Invalid:
    return { true, false };
  default:
    return { false, false };
  }
}

// See core_clock.h.
RtcState state_after_store(RtcState prev, StoreResult r)
{
  if (r == StoreResult::Written)
  {
    return { true, true };
  }
  if (r == StoreResult::Failed)
  {
    return { false, prev.time_valid };
  }
  return prev;
}

// See core_clock.h.
bool storable(int64_t now)
{
  return now >= kMinValidEpoch;
}

// See core_clock.h.
bool store_log_needed(StoreResult last, StoreResult now)
{
  return last != now;
}

// See core_clock.h.  Each step runs only after the previous one succeeded, so a stopped counter is never read and an
// invalid time never reaches the system clock.
RestoreResult restore(const RestoreIo &io)
{
  RestoreResult r{ RestoreOutcome::BusDown, 0, 0 };
  if (!io.bus_up)
  {
    return r;
  }
  bool trusted = false;
  r.bus = io.control1(trusted);
  if (r.bus != 0)
  {
    r.outcome = RestoreOutcome::Control1Failed;
    return r;
  }
  if (!trusted)
  {
    r.outcome = RestoreOutcome::Untrusted;
    return r;
  }
  int64_t epoch = 0;
  bool valid = false;
  r.bus = io.read(epoch, valid);
  if (r.bus != 0)
  {
    r.outcome = RestoreOutcome::ReadFailed;
    return r;
  }
  if (!valid)
  {
    r.outcome = RestoreOutcome::Invalid;
    return r;
  }
  r.epoch = epoch;
  r.outcome = io.set_time(epoch) ? RestoreOutcome::Restored : RestoreOutcome::SetFailed;
  return r;
}

} // namespace core_clock
