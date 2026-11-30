// Connect request slots of the net task (see connect_queue.h for the state machine and the ownership rule).

#include "connect_queue.h"

#include <cerrno>

namespace net_connect
{
namespace
{

constexpr std::uint32_t kStateMask = 0xffu;
constexpr std::uint32_t kGenerationMask = 0xffffffu;

// State part of a slot word.
State state_of(std::uint32_t word)
{
  return static_cast<State>(word & kStateMask);
}

// Generation part of a slot word.
std::uint32_t generation_of(std::uint32_t word)
{
  return word >> 8;
}

// Slot word of `generation` (24 bits kept) and `state`.
std::uint32_t make_word(std::uint32_t generation, State state)
{
  return ((generation & kGenerationMask) << 8) | static_cast<std::uint32_t>(state);
}

} // namespace

// Claims the first free slot (Free -> Filling with the next generation), writes the request, publishes it Queued.
Ticket Queue::post(const Request &req)
{
  for (std::size_t i = 0; i < count_; ++i)
  {
    Slot &s = slots_[i];
    std::uint32_t word = s.word.load(std::memory_order_acquire);
    if (state_of(word) != State::Free)
    {
      continue;
    }
    const std::uint32_t generation = (generation_of(word) + 1) & kGenerationMask;
    if (!s.word.compare_exchange_strong(word, make_word(generation, State::Filling), std::memory_order_acq_rel))
    {
      continue;
    }
    s.request = req;
    s.err = 0;
    s.word.store(make_word(generation, State::Queued), std::memory_order_release);
    return (generation << 8) | static_cast<std::uint32_t>(i + 1);
  }
  return kNoTicket;
}

// Index byte minus one, bounded by the slot count; the generation from the upper 24 bits.
Slot *Queue::slot_of(Ticket ticket, std::uint32_t &generation) const
{
  const std::size_t index = ticket & kStateMask;
  if (index == 0 || index > count_)
  {
    return nullptr;
  }
  generation = ticket >> 8;
  return &slots_[index - 1];
}

// Pending while queued or running; a finished result is swapped to Free and returned; anything else is Unknown.
Outcome Queue::take(Ticket ticket)
{
  std::uint32_t generation = 0;
  Slot *s = slot_of(ticket, generation);
  if (s == nullptr)
  {
    return {};
  }
  std::uint32_t word = s->word.load(std::memory_order_acquire);
  for (;;)
  {
    if (generation_of(word) != generation)
    {
      return {};
    }
    const State state = state_of(word);
    if (state == State::Queued || state == State::Running)
    {
      return {Progress::Pending, 0};
    }
    if (state != State::Started && state != State::Failed)
    {
      return {};
    }
    const Outcome out{state == State::Started ? Progress::Started : Progress::Failed, s->err};
    if (s->word.compare_exchange_weak(word, make_word(generation, State::Free), std::memory_order_acq_rel))
    {
      return out;
    }
  }
}

// Queued, Started, Failed -> Free (poster closes); Running -> Abandoned (net closes); stale, spent or Abandoned: the
// net task holds the socket only for Abandoned.
bool Queue::release(Ticket ticket)
{
  std::uint32_t generation = 0;
  Slot *s = slot_of(ticket, generation);
  if (s == nullptr)
  {
    return true;
  }
  std::uint32_t word = s->word.load(std::memory_order_acquire);
  for (;;)
  {
    if (generation_of(word) != generation)
    {
      return true;
    }
    const State state = state_of(word);
    State next = State::Free;
    if (state == State::Running)
    {
      next = State::Abandoned;
    }
    else if (state == State::Abandoned)
    {
      return false;
    }
    else if (state != State::Queued && state != State::Started && state != State::Failed)
    {
      return true;
    }
    if (s->word.compare_exchange_weak(word, make_word(generation, next), std::memory_order_acq_rel))
    {
      return next == State::Free;
    }
  }
}

// First Queued slot swapped to Running; a slot released meanwhile fails the swap and is skipped.
bool Queue::begin(std::size_t &index, Request &out)
{
  for (std::size_t i = 0; i < count_; ++i)
  {
    Slot &s = slots_[i];
    std::uint32_t word = s.word.load(std::memory_order_acquire);
    if (state_of(word) != State::Queued)
    {
      continue;
    }
    if (s.word.compare_exchange_strong(word, make_word(generation_of(word), State::Running),
                                       std::memory_order_acq_rel))
    {
      index = i;
      out = s.request;
      return true;
    }
  }
  return false;
}

// Running -> Started/Failed (err published with the state); Abandoned -> Free and the caller closes the socket.
bool Queue::finish(std::size_t index, int rc, int err)
{
  if (index >= count_)
  {
    return false;
  }
  Slot &s = slots_[index];
  const bool started = connect_started(rc, err);
  std::uint32_t word = s.word.load(std::memory_order_acquire);
  for (;;)
  {
    const State state = state_of(word);
    const std::uint32_t generation = generation_of(word);
    if (state == State::Running)
    {
      s.err = started ? 0 : err;
      if (s.word.compare_exchange_weak(word, make_word(generation, started ? State::Started : State::Failed),
                                       std::memory_order_acq_rel))
      {
        return false;
      }
    }
    else if (state == State::Abandoned)
    {
      if (s.word.compare_exchange_weak(word, make_word(generation, State::Free), std::memory_order_acq_rel))
      {
        return true;
      }
    }
    else
    {
      return false;
    }
  }
}

// 0 = connected at once; EINPROGRESS = the non-blocking connect runs.
bool connect_started(int rc, int err)
{
  return rc == 0 || err == EINPROGRESS;
}

// Unsigned difference handles the wrap of the tick counter.
std::uint32_t wait_left(std::uint32_t started, std::uint32_t now, std::uint32_t period)
{
  const std::uint32_t elapsed = now - started;
  return elapsed >= period ? 0 : period - elapsed;
}

} // namespace net_connect
