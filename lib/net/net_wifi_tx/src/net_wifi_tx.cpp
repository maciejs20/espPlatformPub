// Wi-Fi transmit power limit choice and tracker (net_wifi_tx.h).

#include "net_wifi_tx.h"

namespace net_tx
{

// kAuto or a value in the driver range.
bool valid_request(int8_t request)
{
  return request == kAuto || (request >= kMinQdbm && request <= kMaxQdbm);
}

// The requested limit without the AP; otherwise the baseline (0 while unknown = no call).
int8_t wanted(int8_t request, bool ap_active, int8_t baseline)
{
  if (request != kAuto && !ap_active)
  {
    return request;
  }
  return baseline;
}

// Call needed after an interface restart, or for a new limit that has not just failed; never for 0.
bool TxTracker::needs_apply(int8_t want) const
{
  if (want == kAuto)
  {
    return false;
  }
  if (restart_)
  {
    return true;
  }
  if (failed_ && want == failed_q_)
  {
    return false;
  }
  return want != applied_;
}

// Records a successful call; clears the restart request and the failure.
bool TxTracker::on_applied(int8_t q)
{
  const bool changed = q != applied_;
  applied_ = q;
  failed_ = false;
  restart_ = false;
  return changed;
}

// Records a failed call; the applied limit stays what the radio still has.
bool TxTracker::on_failed(int8_t q)
{
  const bool first = !failed_ || failed_q_ != q;
  failed_ = true;
  failed_q_ = q;
  restart_ = false;
  return first;
}

// Interface restart: the next pass calls the driver again, also after a failure.
void TxTracker::on_interface_restart()
{
  restart_ = true;
  failed_ = false;
}

// Limit of the last successful call.
int8_t TxTracker::applied() const
{
  return applied_;
}

} // namespace net_tx
