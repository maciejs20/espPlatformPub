#pragma once

// PSRAM health decisions (Z-187): when free PSRAM counts as low for the dashboard and the screen, and when
// the one boot line with the PSRAM figures is written.  Pure logic, callable from any task; the caller
// reads the heap figures (heap_caps_*) and keeps the `reported` flag in its own task.

#include <cstddef>
#include <cstdint>

namespace psram_health
{

// True when a board with PSRAM (`total` > 0) has fewer than `threshold` bytes free.
bool is_low(std::size_t total, std::size_t free, std::size_t threshold);

// True once (sets `reported`): when the start is done (`started`) and `now_ms` >= `after_ms`, or at the
// latest when `now_ms` >= `max_ms` (a module that never finishes its start does not hide the line).
bool should_report(bool &reported, bool started, std::uint32_t now_ms, std::uint32_t after_ms,
                   std::uint32_t max_ms);

// Boot memory stages (0.2.7): each stage (display, ui, Wi-Fi up, CLU project loaded, plugins, MQTT connected) gets
// one log line with the internal RAM figures the first time it is reached.  Stage numbers 0..31.
class StageOnce
{
public:
  // True only the first time `reached` is true for `stage` (marks it done); false for a stage above 31.
  bool due(std::uint8_t stage, bool reached);
  // True after due() returned true for `stage`.
  bool done(std::uint8_t stage) const;

private:
  std::uint32_t mask_ = 0;
};

} // namespace psram_health
