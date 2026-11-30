#pragma once

// Boot memory report (0.2.7): one log line per boot stage with the internal RAM figures (free, largest free
// block, minimum free since boot) and PSRAM free (left out on a board without PSRAM), and one line with the internal
// heap regions (the main D/IRAM region and the separate SRAM2 region of about 32 KB have their own largest block).
// Measures the SRAM reduction of 0.2.7 on the board.
//
// Threads: any task, never from an interrupt; only at the boot stages, never in a work loop.  The heap walk runs in
// the esp_timer task (core 0, CR-4) and the caller blocks until it ends, at most cfg::kMemReportWaitMs (200 ms);
// stages are reported one at a time.

namespace mem_report
{

// Logs the memory figures of boot stage `stage` (a string literal such as "display").
void log_stage(const char *stage);

} // namespace mem_report
