#pragma once

// Log console on the native USB-Serial-JTAG port (board::kConsole UsbJtag: KC868-A2v3, operator 2026-10-27, Z-792).
// Thin header: declarations only, included by core/log.cpp on every board; log_usb.cpp is built only on a board with
// the usb_console feature (scripts/build/features.py) and the calls sit under `if constexpr`.
// Threads: begin() once from the console task (the driver interrupt lands on its core 0); write() from the console
// task or the direct fallback of applog (under the console line mutex); flush() from the task that restarts.

#include <cstddef>

#include "log_ring.h"

namespace applog::usb
{

// Installs the USB-Serial-JTAG driver with its TX ring (cfg::kLogUsbTxBuffer) unless something installed it before;
// returns true when the driver is installed.  The download/JTAG function of the port stays as it is.
bool begin();

// Writes one console line without blocking (timeout 0): Dropped without a connected host (no SOF frames, the line is
// not written), Retry when the TX ring had no room, Sent otherwise.
logring::ConsoleWrite write(const char *line, size_t len);

// Waits at most cfg::kLogUsbFlushWaitMs for the TX ring to reach the host; nothing without a connected host.
void flush();

} // namespace applog::usb
