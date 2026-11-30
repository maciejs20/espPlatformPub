#pragma once

// Last good value of a status snapshot (Z-152).  A status getter that has to wait for a lock with a
// time limit returns a copy with `read_ok` false when the wait ran out; that copy is empty and must
// not be taken as the real state (an empty CLU snapshot says "Lua not loaded", which would put
// the outputs to their safe values).  The reader keeps the value it had and uses it until the next
// successful read.
//
// Threads: no shared state; a Held<T> belongs to the one task that updates and reads it.

#include <cstdint>

namespace status_hold
{

// Returns `fresh` when the read got the lock (`read_ok`), otherwise `last`.
template <class T> const T &pick(bool read_ok, const T &fresh, const T &last)
{
  return read_ok ? fresh : last;
}

// True when the Lua scripts have just been (re)loaded: Lua is loaded now and either it was not before or
// the load counter moved.  A reload too fast to show `lua_loaded` false between two reads is seen by the
// load counter (`Snapshot::lua_loads`); a counter change while Lua is not loaded is not a load.
inline bool lua_reloaded(bool lua_now, std::uint32_t loads_now, bool lua_before, std::uint32_t loads_before)
{
  return lua_now && (!lua_before || loads_now != loads_before);
}

// The last value of a status read.  Starts as a value-initialised T with known() false.
template <class T>
class Held
{
public:
  // Takes `fresh` when `read_ok` (known() becomes true); otherwise keeps the previous value.  Returns
  // the value in effect after the call.
  const T &update(bool read_ok, const T &fresh)
  {
    if (read_ok)
    {
      value_ = fresh;
      known_ = true;
    }
    return value_;
  }

  // The value in effect (value-initialised before the first successful read).
  const T &value() const { return value_; }
  // True after at least one successful read.
  bool known() const { return known_; }

private:
  T value_{};
  bool known_ = false;
};

} // namespace status_hold
