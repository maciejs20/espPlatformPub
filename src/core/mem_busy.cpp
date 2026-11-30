// "Large internal-RAM work in progress" flag (mem_busy.h, Z-742): a count of the Scopes alive.

#include "core/mem_busy.h"

#include <atomic>

namespace mem_busy
{
namespace
{

// Scopes alive; a module static, so in internal RAM (the read-modify-write below fails on PSRAM).
std::atomic<std::uint8_t> s_count{0};

} // namespace

// One more holder.
Scope::Scope()
{
  s_count.fetch_add(1, std::memory_order_acq_rel);
}

// One holder less.
Scope::~Scope()
{
  s_count.fetch_sub(1, std::memory_order_acq_rel);
}

// Any holder alive.
bool active()
{
  return s_count.load(std::memory_order_acquire) != 0;
}

} // namespace mem_busy
