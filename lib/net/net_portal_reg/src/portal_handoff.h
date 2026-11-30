#pragma once

// Bookkeeping of the startupPortal exchange the owner of the schedule (the net task) hands to a worker task (Z-853,
// 0.5.26): whether the schedule may be polled, whether a new exchange may start and whether a finished result still
// belongs to the schedule (hardware-free).
//
// The worker runs one exchange at a time.  While the exchange of the current schedule is in flight the owner does not
// poll the Scheduler: a poll could move the schedule under the running attempt (an own address change would set the
// attempt time that the result then overwrites, an uplink loss would idle the schedule the result then sets
// Registered).  So the schedule sees the same order as when the exchange blocked the owner: poll, action, result,
// poll.  A settings change restarts the schedule (Scheduler::reset()); the exchange started before it belongs to the
// old schedule: the schedule is polled again at once, a new exchange waits until the worker is free, and the old
// result is dropped.
//
// Transitions (B = busy, E = epoch of the schedule, J = epoch of the exchange in flight):
//   started()          -> B, J = E                (only when may_start())
//   settings_changed() -> E + 1                   (an exchange in flight becomes stale)
//   finished()         -> not B; true when J == E (apply the result), false (drop it)
//   may_poll()         -> not B, or J != E
//   may_start()        -> not B
//
// Threads: no lock; one owner task calls every method.

#include <cstdint>

namespace portal_reg
{

// Hand-off state of the owner task (see the file comment).
class Handoff
{
public:
  // The schedule was restarted by a settings change: the exchange in flight (if any) becomes stale.
  void settings_changed();

  // True when the owner may poll the Scheduler: no exchange in flight, or only a stale one.
  bool may_poll() const;

  // True when the worker is free for a new exchange.
  bool may_start() const;

  // An exchange of the current schedule was handed to the worker.  Call only when may_start().
  void started();

  // The worker finished the exchange in flight (or it never reached the worker).  Returns true when its result goes
  // to the schedule, false when the schedule was restarted meanwhile and the result is dropped.  False as well when
  // no exchange was in flight.
  bool finished();

  // True while an exchange is in flight (stale or not).
  bool busy() const { return busy_; }

private:
  uint32_t epoch_ = 0;
  uint32_t job_epoch_ = 0;
  bool busy_ = false;
};

} // namespace portal_reg
