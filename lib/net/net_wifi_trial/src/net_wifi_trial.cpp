// Wi-Fi setup wizard trial: states, reasons, deadline and input checks (net_wifi_trial.h).

#include "net_wifi_trial.h"

namespace wifi_trial
{

namespace
{

// wifi_err_reason_t codes (esp_wifi_types_generic.h, IDF 5.5) of a failed handshake: 4-way handshake timeout,
// MIC failure, auth fail, handshake timeout.
constexpr uint16_t kHandshakeReasons[] = {15, 14, 202, 204};
// Codes of a network not there: beacon timeout, no AP found, and its variants for security, auth mode and RSSI.
constexpr uint16_t kNotFoundReasons[] = {201, 210, 211, 212};

// True when `code` is one of `list`.
template <std::size_t N> bool listed(const uint16_t (&list)[N], uint16_t code)
{
  for (const uint16_t c : list)
  {
    if (c == code)
    {
      return true;
    }
  }
  return false;
}

// True when `c` is a hex digit.
bool hex_digit(char c)
{
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

} // namespace

// API name of a state.
const char *state_name(State s)
{
  switch (s)
  {
  case State::Connecting:
    return "connecting";
  case State::Saving:
    return "saving";
  case State::Restarting:
    return "restarting";
  case State::Failed:
    return "failed";
  case State::Idle:
    break;
  }
  return "idle";
}

// API name of a reason.
const char *reason_name(Reason r)
{
  switch (r)
  {
  case Reason::WrongPassword:
    return "wrongPassword";
  case Reason::NotFound:
    return "notFound";
  case Reason::NoAddress:
    return "noAddress";
  case Reason::Timeout:
    return "timeout";
  case Reason::SaveFailed:
    return "saveFailed";
  case Reason::None:
    break;
  }
  return "";
}

// API name of a stage.
const char *stage_name(Stage s)
{
  switch (s)
  {
  case Stage::Join:
    return "join";
  case Stage::Address:
    return "address";
  case Stage::Save:
    return "save";
  case Stage::Restart:
    return "restart";
  case Stage::None:
    break;
  }
  return "";
}

// Trial deadline from the station timings.
uint32_t deadline_ms(uint32_t connect_timeout_ms, uint32_t scan_ms_per_channel)
{
  return connect_timeout_ms + kScanChannels * scan_ms_per_channel + kDeadlineMarginMs + kNoAddressMs;
}

// SSID check.
Refusal check_ssid(const char *ssid, std::size_t length)
{
  if (ssid == nullptr || length == 0 || length > kSsidMax)
  {
    return Refusal::Invalid;
  }
  for (std::size_t i = 0; i < length; ++i)
  {
    const auto c = static_cast<unsigned char>(ssid[i]);
    if (c < 0x20 || c == 0x7F)
    {
      return Refusal::Invalid;
    }
  }
  return Refusal::None;
}

// Password check.
Refusal check_password(const char *pass, std::size_t length)
{
  if (length == 0)
  {
    return Refusal::None;
  }
  if (pass == nullptr)
  {
    return Refusal::Invalid;
  }
  if (length == kPskHexLength)
  {
    for (std::size_t i = 0; i < length; ++i)
    {
      if (!hex_digit(pass[i]))
      {
        return Refusal::Invalid;
      }
    }
    return Refusal::None;
  }
  if (length < kPassMin || length > kPassMax)
  {
    return Refusal::Invalid;
  }
  for (std::size_t i = 0; i < length; ++i)
  {
    const auto c = static_cast<unsigned char>(pass[i]);
    if (c < 0x20 || c > 0x7E)
    {
      return Refusal::Invalid;
    }
  }
  return Refusal::None;
}

// Start of a trial.
bool Trial::start(uint32_t now, uint32_t deadline)
{
  if (state_ != State::Idle && state_ != State::Failed)
  {
    return false;
  }
  *this = Trial();
  state_ = State::Connecting;
  started_ = now;
  deadline_ = deadline;
  return true;
}

// Disconnect with a reason code: handshake failures count, a missing network fails at once.
void Trial::disconnected(uint16_t reason, uint32_t now)
{
  (void)now;
  if (state_ != State::Connecting)
  {
    return;
  }
  associated_ = false;
  if (listed(kHandshakeReasons, reason))
  {
    if (++handshake_hits_ >= kWrongPasswordHits)
    {
      fail(Reason::WrongPassword);
    }
  }
  else if (listed(kNotFoundReasons, reason))
  {
    if (map_attempt_ && !by_name_done_)
    {
      // the mapped access point is gone: one connect by name instead of a failure
      map_attempt_ = false;
      by_name_done_ = true;
      by_name_pending_ = true;
      return;
    }
    map_attempt_ = false;
    fail(Reason::NotFound);
  }
}

// The running connect is by the AP map.
void Trial::map_attempt()
{
  if (state_ == State::Connecting)
  {
    map_attempt_ = true;
  }
}

// Stage from the state and the association.
Stage Trial::stage() const
{
  switch (state_)
  {
  case State::Connecting:
    return associated_ ? Stage::Address : Stage::Join;
  case State::Saving:
    return Stage::Save;
  case State::Restarting:
    return Stage::Restart;
  case State::Idle:
  case State::Failed:
    break;
  }
  return Stage::None;
}

// Time left of the running stage (wrap-safe differences, clamped at 0).
uint32_t Trial::remaining_ms(uint32_t now) const
{
  uint32_t passed = 0;
  uint32_t total = 0;
  switch (stage())
  {
  case Stage::Join:
    passed = now - started_;
    total = deadline_;
    break;
  case Stage::Address:
    passed = now - associated_at_;
    total = kNoAddressMs;
    break;
  case Stage::Restart:
    passed = now - stored_at_;
    total = restart_at() - stored_at_;
    break;
  default:
    return 0;
  }
  return passed >= total ? 0 : total - passed;
}

// A scan without the SSID.
void Trial::scan_missed(uint32_t now)
{
  (void)now;
  if (state_ == State::Connecting && ++scan_misses_ >= kScanMisses)
  {
    fail(Reason::NotFound);
  }
}

// Association: the DHCP wait starts.
void Trial::associated(uint32_t now)
{
  if (state_ == State::Connecting)
  {
    associated_ = true;
    associated_at_ = now;
  }
}

// An address: the credentials work.
void Trial::got_ip(uint32_t now)
{
  (void)now;
  if (state_ == State::Connecting)
  {
    state_ = State::Saving;
  }
}

// The product's store result.
void Trial::stored(bool ok, uint32_t now)
{
  if (state_ != State::Saving)
  {
    return;
  }
  if (!ok)
  {
    fail(Reason::SaveFailed);
    return;
  }
  state_ = State::Restarting;
  stored_at_ = now;
}

// First read of the result by the page.
void Trial::seen(uint32_t now)
{
  if (state_ == State::Restarting && !seen_)
  {
    seen_ = true;
    seen_at_ = now;
  }
}

// Timeouts, the one-time drop of a failed trial and the restart time.
Action Trial::step(uint32_t now)
{
  Action a;
  if (state_ == State::Connecting)
  {
    if (now - started_ >= deadline_)
    {
      fail(Reason::Timeout);
    }
    else if (associated_ && now - associated_at_ >= kNoAddressMs)
    {
      fail(Reason::NoAddress);
    }
  }
  if (by_name_pending_ && state_ == State::Connecting)
  {
    a.connect_by_name = true;
  }
  by_name_pending_ = false;
  if (state_ == State::Failed && !dropped_)
  {
    dropped_ = true;
    a.drop_trial = true;
  }
  if (state_ == State::Restarting && now - stored_at_ >= restart_at() - stored_at_)
  {
    a.restart = true;
  }
  return a;
}

// Countdown in whole seconds, rounded up.
uint32_t Trial::restart_in_s(uint32_t now) const
{
  if (state_ != State::Restarting)
  {
    return 0;
  }
  const uint32_t passed = now - stored_at_;
  const uint32_t total = restart_at() - stored_at_;
  return passed >= total ? 0 : (total - passed + 999) / 1000;
}

// Ends the trial with `r`; the next step drops its credentials.
void Trial::fail(Reason r)
{
  state_ = State::Failed;
  reason_ = r;
  dropped_ = false;
}

// Restart time: the earlier of first read + kSeenRestartMs and store + kUnseenRestartMs.
uint32_t Trial::restart_at() const
{
  uint32_t offset = kUnseenRestartMs;
  if (seen_)
  {
    const uint32_t seen_offset = (seen_at_ - stored_at_) + kSeenRestartMs;
    if (seen_offset < offset)
    {
      offset = seen_offset;
    }
  }
  return stored_at_ + offset;
}

} // namespace wifi_trial
