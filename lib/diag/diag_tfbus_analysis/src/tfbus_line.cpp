// Line facts of the TF-Bus: the end time of a UART chunk (see tfbus_line.h).

#include "tfbus_line.h"

namespace diag_tfbus_analysis
{

// The time-out event comes kRxTimeoutChars characters after the last byte; a threshold event right after it.
uint64_t chunk_end_us(uint64_t event_us, bool timeout_flag)
{
  if (!timeout_flag)
  {
    return event_us;
  }
  const uint64_t idle_us = static_cast<uint64_t>(kRxTimeoutChars) * kCharNs / 1000u;
  return event_us > idle_us ? event_us - idle_us : 0;
}

} // namespace diag_tfbus_analysis
