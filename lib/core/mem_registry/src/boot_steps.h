#pragma once

// Boot memory breakdown (Z-515): the internal RAM each named start step took, measured as the free internal heap
// before and after the step (heap_caps_get_free_size).  The firmware measures, this table keeps one row per step
// name and owner: a step that runs again later (a reconnect, a reload) keeps its first row, so the table shows the
// start only.  The figures are of the whole heap: a task that allocates while another step runs adds its bytes to
// that step, so the steps of tasks that start together are approximate (the steps of the boot run in parallel tasks).
//
// Threads: no shared state; the firmware guards its one table with a lock.

#include <cstddef>
#include <cstdint>

namespace mem_registry
{

// Internal RAM taken by one start step: `taken` = free before − free after (negative when the step freed more than
// it took), `free_after` = free internal bytes right after it, `largest_after` = the largest free internal block right
// after it (LITE stage 4c: on every board).  `name` and `owner` (the module's log tag) are string
// literals that live for the whole run.
struct BootStep
{
  const char *name = nullptr;
  const char *owner = nullptr;
  std::int32_t taken = 0;
  std::uint32_t free_after = 0;
  std::uint32_t largest_after = 0;
};

// Bytes a step took from `free_before` and `free_after` (signed: a step may free more than it takes).
constexpr std::int32_t taken_bytes(std::uint32_t free_before, std::uint32_t free_after)
{
  return static_cast<std::int32_t>(static_cast<std::int64_t>(free_before) - static_cast<std::int64_t>(free_after));
}

// Outcome of BootSteps::add().
enum class StepAdd : std::uint8_t
{
  Added,    // a new row
  Repeated, // a row of this name and owner exists: the first measurement stays
  Full,     // the table is full: counted in dropped()
  Invalid,  // no name or no owner
};

// The rows of one boot in the order the steps ended.
class BootSteps
{
public:
  // Rows of one boot: about 30 steps are measured (app, net, CLU, plugins, mqtt); 40 leave room for new ones.
  static constexpr std::size_t kCap = 40;

  // Adds the step `name` of `owner` measured from `free_before` to `free_after` (largest free block after it
  // `largest_after`) unless a row of the same name and
  // owner exists (names compared by text) or the table is full.
  StepAdd add(const char *name, const char *owner, std::uint32_t free_before, std::uint32_t free_after,
              std::uint32_t largest_after = 0);
  // Rows so far.
  std::size_t count() const { return count_; }
  // Row `i` (i < count()).
  const BootStep &at(std::size_t i) const { return steps_[i]; }
  // Steps that found the table full.
  std::uint32_t dropped() const { return dropped_; }
  // Sum of `taken` of the rows of `owner` (compared by text); every row when `owner` is nullptr.
  std::int32_t total(const char *owner) const;

private:
  BootStep steps_[kCap]{};
  std::size_t count_ = 0;
  std::uint32_t dropped_ = 0;
};

} // namespace mem_registry
