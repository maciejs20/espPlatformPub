// One-slot request handoff of the fault notifier (notify_handoff.h): the transitions of its state table.

#include "notify_handoff.h"

namespace notify
{

// See notify_handoff.h.
bool Handoff::move(HandoffState from, HandoffState to)
{
  return state_.compare_exchange_strong(from, to);
}

// See notify_handoff.h.
bool Handoff::ask()
{
  return move(HandoffState::Idle, HandoffState::Asked);
}

// See notify_handoff.h.
bool Handoff::claim()
{
  return move(HandoffState::Asked, HandoffState::Claimed);
}

// See notify_handoff.h.
bool Handoff::finish()
{
  if (move(HandoffState::Claimed, HandoffState::Done))
  {
    return true;
  }
  move(HandoffState::Abandoned, HandoffState::Idle);
  return false;
}

// See notify_handoff.h.
bool Handoff::done() const
{
  return state_.load() == HandoffState::Done;
}

// See notify_handoff.h.
void Handoff::take()
{
  move(HandoffState::Done, HandoffState::Idle);
}

// See notify_handoff.h.
bool Handoff::drop()
{
  return move(HandoffState::Asked, HandoffState::Idle);
}

// See notify_handoff.h.
bool Handoff::abandon()
{
  return move(HandoffState::Claimed, HandoffState::Abandoned);
}

} // namespace notify
