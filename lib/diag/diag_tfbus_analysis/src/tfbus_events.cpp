// Names of the TF-Bus analysis's bus error kinds (see tfbus_events.h).

#include "tfbus_events.h"

namespace diag_tfbus_analysis
{

// JSON names in the order of ErrorKind (the web page and decode.py use the same names).
const char *error_name(ErrorKind k)
{
  static constexpr const char *kNames[kErrorKinds] = {
      "framing",    "break",         "fifo_overflow", "buffer_full", "bad_xor",    "truncated",
      "garbage",    "collision",     "missing_reply", "late_reply",  "retry",      "orphan_reply",
      "extra_reply", "bad_length",   "nack",          "onewire_error", "onewire_85", "dali_power"};
  const auto i = static_cast<std::size_t>(k);
  return i < kErrorKinds ? kNames[i] : "?";
}

} // namespace diag_tfbus_analysis
