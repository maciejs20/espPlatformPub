// Bus error table of the TF-Bus analysis: counts per kind and the error groups (see tfbus_errlog.h).

#include "tfbus_errlog.h"

#include <cstring>

namespace diag_tfbus_analysis
{

namespace
{

// Detail that keys a group: the retry number does not split it.
uint8_t group_detail(const ErrorEvent &e)
{
  return e.kind == ErrorKind::Retry ? 0 : e.detail;
}

// Copies the last occurrence `e` into group `g`.
void take_last(LoggedError &g, const ErrorEvent &e)
{
  g.t_us = e.t_us;
  g.req_end_us = e.req_end_us;
  g.hw = e.hw;
  g.family = e.family;
  g.len = e.len < kMaxFrame ? e.len : static_cast<uint8_t>(kMaxFrame);
  g.req_len = e.req_len < kMaxFrame ? e.req_len : static_cast<uint8_t>(kMaxFrame);
  if (g.len != 0)
  {
    std::memcpy(g.bytes, e.bytes, g.len);
  }
  if (g.req_len != 0)
  {
    std::memcpy(g.req, e.req, g.req_len);
  }
}

} // namespace

// No groups, zero counts.
void ErrorLog::clear()
{
  size_ = 0;
  total_ = 0;
  overflow_ = 0;
  std::memset(counts_, 0, sizeof counts_);
}

// Counted first; then the group is updated (or created at the front).
void ErrorLog::add(const ErrorEvent &e)
{
  const auto k = static_cast<std::size_t>(e.kind);
  if (k < kErrorKinds)
  {
    ++counts_[k];
  }
  ++total_;
  std::size_t g = find(e);
  if (g == size_)
  {
    if (size_ == kErrorGroups)
    {
      ++overflow_;
      return;
    }
    groups_[g] = LoggedError{};
    groups_[g].kind = e.kind;
    groups_[g].addr = e.addr;
    groups_[g].detail = group_detail(e);
    groups_[g].first_us = e.t_us;
    order_[size_] = static_cast<uint8_t>(g);
    ++size_;
  }
  LoggedError &x = groups_[g];
  ++x.count;
  if (e.kind == ErrorKind::Retry && e.detail > x.detail)
  {
    x.detail = e.detail;
  }
  take_last(x, e);
  to_front(g);
}

// 0 outside the enum.
uint32_t ErrorLog::count(ErrorKind k) const
{
  const auto i = static_cast<std::size_t>(k);
  return i < kErrorKinds ? counts_[i] : 0;
}

// By the order of the last times.
bool ErrorLog::get(std::size_t i, LoggedError &out) const
{
  if (i >= size_)
  {
    return false;
  }
  out = groups_[order_[i]];
  return true;
}

// Kind, address and the group detail.
std::size_t ErrorLog::find(const ErrorEvent &e) const
{
  const uint8_t detail = group_detail(e);
  for (std::size_t g = 0; g < size_; ++g)
  {
    const LoggedError &x = groups_[g];
    if (x.kind == e.kind && x.addr == e.addr && (e.kind == ErrorKind::Retry || x.detail == detail))
    {
      return g;
    }
  }
  return size_;
}

// Shifts the newer ones back by one.
void ErrorLog::to_front(std::size_t g)
{
  std::size_t pos = 0;
  while (pos < size_ && order_[pos] != g)
  {
    ++pos;
  }
  for (; pos > 0; --pos)
  {
    order_[pos] = order_[pos - 1u];
  }
  order_[0] = static_cast<uint8_t>(g);
}

} // namespace diag_tfbus_analysis
