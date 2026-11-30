#pragma once

// The board start the shared code calls (docs/contract.md, "Product headers").  The fixture board has no parts of its
// own to start.  Any task.

namespace bsp
{

// Combined state of the board hardware.
struct Status
{
  bool rtc_time_set = false; // the system time was set from a board RTC at boot
};

// Copy of the combined status.
Status status();

// Writes the system time to the board RTC; true when written.  The fixture board has none.
bool rtc_store_now();

} // namespace bsp
