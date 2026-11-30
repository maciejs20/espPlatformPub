#pragma once

// "Large internal-RAM work in progress" flag (Z-742): code whose temporary blocks lower the free internal RAM for a
// while (every web request: its reply blocks and lwIP's copy of the data sent) holds a Scope; a check that decides
// from the free RAM (the MQTT session start check) waits while any Scope is held instead of reading those blocks as
// missing room.
//
// Threads: any task; the count is a std::atomic in internal RAM (fetch_add/fetch_sub, project rules), no lock.
// Invariant: every Scope adds one on construction and takes it off on destruction, so the count is the number of
// Scopes alive.

#include <cstdint>

namespace mem_busy
{

// Marks the work of one block of code (RAII; not copyable).
class Scope
{
public:
  Scope();
  ~Scope();
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
};

// True while at least one Scope is alive.
bool active();

} // namespace mem_busy
