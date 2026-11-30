#pragma once

// One-slot request handoff between an asking task (httpd) and the notifier's owner task, used for the admin's test
// request (review R-19). The owner claims a request before it carries it out, so the asker's time limit can drop a
// request only while nobody works on it: a request given up after the claim is carried out, and the slot stays busy
// until the owner finished, so a second request cannot start a second one meanwhile.
//
// State table (one atomic byte):
//   Idle      --ask (asker)-->       Asked
//   Asked     --claim (owner)-->     Claimed   --drop (asker)-->    Idle (never carried out)
//   Claimed   --finish (owner)-->    Done      --abandon (asker)--> Abandoned
//   Done      --take (asker)-->      Idle (the answer was read)
//   Abandoned --finish (owner)-->    Idle (nobody reads the answer)
// The answer itself is the caller's: the owner writes it between claim() and finish(), the asker reads it after
// done() and before take(); the sequentially consistent atomic orders both.
//
// Thread-safety: ask, done, drop, abandon and take from the one asking task; claim and finish from the one owner task.
// Lock-free; the object must live in internal RAM (compare-exchange fails on PSRAM on Xtensa).

#include <atomic>
#include <cstdint>

namespace notify
{

// State of the slot (table above).
enum class HandoffState : uint8_t
{
  Idle,
  Asked,     // waiting for the owner
  Claimed,   // the owner carries it out
  Done,      // the answer is written
  Abandoned, // given up by the asker after the claim: the owner frees the slot when it finishes
};

// The slot (file header).
class Handoff
{
public:
  // Asker: opens a request; false while another one has not ended (busy).
  bool ask();
  // Owner: takes the open request; false when none is open (nothing to carry out).
  bool claim();
  // Owner, after writing the answer of its claimed request: true when the asker waits for it (Done), false when the
  // asker gave it up (the slot is free again) or nothing was claimed (no change).
  bool finish();
  // Asker: whether the answer is written.
  bool done() const;
  // Asker, after reading the answer: frees the slot; no change unless Done.
  void take();
  // Asker at its time limit: drops the request while it is unclaimed (true, never carried out); false once the owner
  // claimed it or nothing is open.
  bool drop();
  // Asker, giving up a claimed request: true when it was still running (the owner frees the slot), false when the
  // answer was written meanwhile (read it, then take()) or nothing was claimed.
  bool abandon();

private:
  // Moves `from` to `to` atomically; false when the state was not `from`.
  bool move(HandoffState from, HandoffState to);

  std::atomic<HandoffState> state_{ HandoffState::Idle };
};

} // namespace notify
