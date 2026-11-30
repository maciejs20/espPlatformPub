#pragma once

// Serial wait at start (B7 0.5.0, Z-882): after power-on or a USB reset the panel waits for a terminal to open,
// except when the CLU emulation has a stored project (op. 2026-10-29: "in CLU mode with projects we cannot wait
// at start" - after a power cut the emulation starts at once, like the CLU).  A software restart, watchdog, panic,
// brown-out or deep-sleep wake-up never waits (operator 2026-10-08).
//
// Pure logic, no shared state: any task.

#include <cstdint>

namespace boot_wait
{

// Reset cause, reduced to what the decision needs.
enum class Reset : std::uint8_t
{
  PowerOn, // power applied (also after a power cut)
  Usb,     // reset by the USB serial/JTAG peripheral
  Other,   // software restart, watchdog, panic, brown-out, deep-sleep wake-up, unknown
};

// Outcome of the decision.
enum class Decision : std::uint8_t
{
  NoWait,      // not a power-on or USB reset
  Wait,        // power-on or USB reset without a stored project: wait for a terminal
  SkipProject, // power-on or USB reset with a stored CLU project: start at once
};

// Decides the serial wait: `clu` = the image has the CLU emulation, `project_stored` = a:\MAIN.LUA exists.
Decision decide(Reset reset, bool clu, bool project_stored);

} // namespace boot_wait
