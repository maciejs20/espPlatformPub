// Hand-off bookkeeping of the startupPortal exchange between the schedule owner and the worker task
// (portal_handoff.h).

#include "portal_handoff.h"

namespace portal_reg
{

// A new schedule epoch: the result of an exchange started before is dropped by finished().
void Handoff::settings_changed()
{
  ++epoch_;
}

// Polling is safe while nothing runs, or while only an exchange of an earlier schedule runs (its result is dropped).
bool Handoff::may_poll() const
{
  return !busy_ || job_epoch_ != epoch_;
}

// One exchange at a time: a new one only when the worker is free.
bool Handoff::may_start() const
{
  return !busy_;
}

// The exchange in flight belongs to the current schedule epoch.
void Handoff::started()
{
  busy_ = true;
  job_epoch_ = epoch_;
}

// Frees the worker slot; the result counts only for the epoch it was started in.
bool Handoff::finished()
{
  if (!busy_)
  {
    return false;
  }
  busy_ = false;
  return job_epoch_ == epoch_;
}

} // namespace portal_reg
