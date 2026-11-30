#pragma once
// TCP connect requests handed from other tasks to the net task (Z-878, op. 2026-10-29 option C): with lwIP core
// locking connect() computes the initial sequence number in the calling task, which asserts on a task whose stack is
// in PSRAM; so a task with such a stack creates its non-blocking socket and posts the connect, the net task (internal stack)
// runs connect(), and the poster follows the result and then the connection itself as before.
//
// Request state machine of one slot (one atomic word: generation << 8 | State):
//   Free      --post-->            Filling (generation + 1) --post--> Queued   (ticket returned)
//   Queued    --begin (net)-->     Running                  --release--> Free (poster closes the socket)
//   Running   --finish (net)-->    Started | Failed         --release--> Abandoned (net closes after connect())
//   Started | Failed --take-->     Free (the result, once)  --release--> Free (poster closes the socket)
//   Abandoned --finish (net)-->    Free (finish() tells the net task to close the socket)
// A ticket names a slot and its generation: a ticket of an earlier generation (spent, or the slot reused) is stale.
// Ownership: the socket belongs to the poster except while its slot is Running; release() is the only way to give a
// ticket up before its result is taken, so the poster never closes a socket the net task is connecting.
//
// Thread-safety: post(), take() and release() from any task (the ticket owner calls take/release, once per ticket
// after a terminal result or release); begin() and finish() only from the one executing task.  Lock-free; the slots
// must live in internal RAM (compare-exchange fails on PSRAM on Xtensa).

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace net_connect
{

// What to connect: an already created non-blocking socket and the IPv4 address/port (host order).
struct Request
{
  int fd = -1;
  std::uint32_t ip = 0;
  std::uint16_t port = 0;
};

// State of a slot (low 8 bits of its word).
enum class State : std::uint8_t
{
  Free,
  Filling,   // taken by a poster that writes the request
  Queued,    // waiting for the net task
  Running,   // the net task runs connect() on it
  Started,   // connect() returned 0 or EINPROGRESS: the poster follows the connection itself
  Failed,    // connect() failed at once (err)
  Abandoned, // released while running: the net task closes the socket after connect()
};

// Ticket of a request: generation << 8 | (slot index + 1); kNoTicket = none.
using Ticket = std::uint32_t;
constexpr Ticket kNoTicket = 0;
// Most slots a queue may have (the index lives in 8 bits of a ticket).
constexpr std::size_t kMaxSlots = 255;

// One request slot.  `request` is written by the poster while Filling and read by the net task once Running; `err`
// is written by the net task before Started/Failed and read by take().
struct Slot
{
  std::atomic<std::uint32_t> word{0};
  Request request{};
  int err = 0;
};

// What the poster learns about its request.
enum class Progress : std::uint8_t
{
  Pending, // queued or running
  Started, // connect() started (or finished): follow the socket (writable + SO_ERROR)
  Failed,  // connect() failed at once with Outcome::err
  Unknown, // no such request: kNoTicket, a stale ticket or one already taken/released
};

// Result of take().
struct Outcome
{
  Progress progress = Progress::Unknown;
  int err = 0; // errno of a Failed connect, else 0
};

// The request queue over `count` slots owned by the caller (static storage in internal RAM).
class Queue
{
public:
  // Uses `slots[0..count)`; `count` at most kMaxSlots (the rest is ignored).
  constexpr Queue(Slot *slots, std::size_t count) : slots_(slots), count_(count > kMaxSlots ? kMaxSlots : count)
  {
  }

  // Queues a connect of `req`; returns its ticket, kNoTicket when every slot is taken.  Any task.
  Ticket post(const Request &req);

  // Progress of `ticket`; a Started or Failed result is returned once and frees the slot (the ticket is spent).
  // The ticket owner.
  Outcome take(Ticket ticket);

  // Gives `ticket` up before its result is taken (the poster closes or drops its socket).  Returns true when the
  // poster closes the socket now (queued, finished, stale or spent ticket), false when the net task closes it after
  // its running connect() (the poster must forget the socket).  The ticket owner, once per ticket.
  bool release(Ticket ticket);

  // Takes the next queued request for the net task: true with its slot `index` and the request (now Running).
  bool begin(std::size_t &index, Request &out);

  // Ends the running request of slot `index` with the connect() return value `rc` and its errno `err`.  Returns true
  // when the request was abandoned meanwhile: the net task closes the socket (the slot is free again).
  bool finish(std::size_t index, int rc, int err);

private:
  // Slot of `ticket` and its generation; nullptr for kNoTicket or an index past the end.
  Slot *slot_of(Ticket ticket, std::uint32_t &generation) const;

  Slot *slots_;
  std::size_t count_;
};

// True when a connect() result means the connection is on its way (0, or EINPROGRESS of a non-blocking socket).
bool connect_started(int rc, int err);

// Ticks left of a wait of `period` begun at `started` at time `now` (wrap-safe tick counter); 0 when it is over.
std::uint32_t wait_left(std::uint32_t started, std::uint32_t now, std::uint32_t period);

} // namespace net_connect
