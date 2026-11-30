#pragma once

// Bus error table of the TF-Bus analysis for the web page: the count of every error
// kind since the capture started, and the recent errors grouped so that a repeat of the same error from the same
// module adds no row.  Group key: error kind, bus address of the context request (0 = none) and the detail, except for
// a retry, whose retry number does not split the group (the group keeps the highest one).  A group keeps its count,
// the first and last time and the bytes and request of its last occurrence; the groups are ordered by their last time,
// newest first.  At most kErrorGroups groups; an error of a new group beyond that only counts in overflow().  The
// capture file keeps every error (a product's capture file may keep every error); this table is only the view.
//
// Value class, no heap (≈ 6 KB, placed in PSRAM by the owner).  One writer (the receive task); readers copy under the
// owner's lock.  Pure logic, tested in test/native/diag/test_tfbus_analysis.

#include <cstddef>
#include <cstdint>

#include "tfbus_events.h"
#include "tfbus_proto.h"

namespace diag_tfbus_analysis
{

// Error groups kept for the web page.
constexpr std::size_t kErrorGroups = 64;

// One error group.
struct LoggedError
{
  ErrorKind kind = ErrorKind::Garbage;
  uint8_t detail = 0;      // the detail of the group (a retry: the highest retry number seen)
  uint8_t addr = 0;        // address, hwType and family of the context request (ErrorEvent)
  uint8_t hw = 0;
  uint8_t family = 0;
  uint8_t len = 0;         // bytes of the last occurrence
  uint8_t req_len = 0;     // request before the last occurrence
  uint32_t count = 0;      // occurrences
  uint64_t first_us = 0;   // time of the first occurrence
  uint64_t t_us = 0;       // time of the last occurrence
  uint64_t req_end_us = 0; // end of the request before the last occurrence
  uint8_t bytes[kMaxFrame] = {};
  uint8_t req[kMaxFrame] = {};
};

// Counts and error groups.
class ErrorLog
{
public:
  // No errors, all counts 0.
  void clear();

  // Counts `e` and adds it to its group (a new group at the front, or overflow() when kErrorGroups are in use); bytes
  // beyond kMaxFrame are cut.
  void add(const ErrorEvent &e);

  // Errors of kind `k` since clear().
  uint32_t count(ErrorKind k) const;

  // Errors of every kind since clear().
  uint32_t total() const { return total_; }

  // Errors of a new group that found no room.
  uint32_t overflow() const { return overflow_; }

  // Groups held (at most kErrorGroups).
  std::size_t size() const { return size_; }

  // Group number `i` by its last time, newest first (0 = the latest) into `out`; false for `i` >= size().
  bool get(std::size_t i, LoggedError &out) const;

private:
  // Index of the group of `e` in groups_, or size_ when it has none.
  std::size_t find(const ErrorEvent &e) const;
  // Moves group index `g` to the front of the order.
  void to_front(std::size_t g);

  LoggedError groups_[kErrorGroups];
  uint8_t order_[kErrorGroups] = {}; // group indexes by last time, newest first
  std::size_t size_ = 0;
  uint32_t counts_[kErrorKinds] = {};
  uint32_t total_ = 0;
  uint32_t overflow_ = 0;
};

} // namespace diag_tfbus_analysis
