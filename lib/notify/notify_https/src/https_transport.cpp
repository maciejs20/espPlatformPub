// HTTPS transport of the notification channels (https_transport.h). The attempts follow send() of the Node HTTPS
// transport: an attempt
// that ended `noAck` (no connection, or the port did not start it) or `busy` is retried after kRetryDelayMs while
// attempts <= retries; every other end is final. `acked` turns true once any attempt reached the gateway.

#include "https_transport.h"

#include <utility>

#include "https_number.h"

namespace notify::https
{

namespace
{

// U+FEFF in UTF-8: the byte order mark the UTF-8 decode of fetch `.text()` drops at the start of a body (WHATWG
// Encoding standard; checked with Node 26).
constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";
// Details of a refusal before any request (send() of http-transport.js).
constexpr const char *kDetailCredentialsMissing = "credentials missing";
constexpr const char *kDetailNoHttpsChannel = "no HTTPS channel";
// Details of a check that cannot start (missingCredentials and check() of http-transport.js).
constexpr const char *kDetailTokenMissing = "token missing";
constexpr const char *kDetailKeysMissing = "token or user key missing";

// The reply as fetch `.text()` hands it to the mapping: a leading byte order mark dropped.
HttpReply decoded(HttpReply reply)
{
  if (reply.body.starts_with(kByteOrderMark))
  {
    reply.body.erase(0, kByteOrderMark.size());
  }
  return reply;
}

// The outcome of a request the port did not start: no connection, the request never left.
HttpOutcome not_started()
{
  HttpOutcome outcome;
  outcome.kind = HttpOutcome::Kind::NoConnection;
  outcome.detail = kDetailNotStarted;
  return outcome;
}

// Reason a check cannot start, from the form's credentials; "" when they are there (missingCredentials).
const char *missing_credentials(Channel channel, const CheckFields &fields)
{
  if (channel == Channel::Szybkisms)
  {
    return fields.szybkisms_token.empty() ? kDetailTokenMissing : "";
  }
  return fields.pushover_token.empty() || fields.pushover_user.empty() ? kDetailKeysMissing : "";
}

} // namespace

// See https_transport.h.
HttpTransport::HttpTransport(std::string_view ref_slug, uint32_t pass_margin_ms)
    : ref_slug_(ref_slug), pass_margin_ms_(pass_margin_ms)
{
}

// See https_transport.h.
std::string timeout_detail(uint32_t limit_ms)
{
  return "timeout after " + std::to_string(limit_ms / 1000) + " s";
}

// See https_transport.h.
std::vector<std::string> secrets_of(const ChannelSettings &settings, const CheckFields *fields)
{
  const CheckFields none;
  const CheckFields &form = fields != nullptr ? *fields : none;
  std::vector<std::string> values = { settings.szybkisms_token,    std::string(form.szybkisms_token),
                                      settings.pushover_token,     std::string(form.pushover_token),
                                      settings.pushover_user,      std::string(form.pushover_user) };
  const NumberCheck number = check_number(settings.szybkisms_number);
  if (number.allowed)
  {
    values.push_back(number.number);
    values.push_back(number.number.substr(3)); // the 9 digits after +48
  }
  values.push_back(settings.szybkisms_number);
  std::erase(values, std::string());
  return values;
}

// See https_transport.h.
void HttpTransport::start(Channel channel, const ChannelSettings &settings, std::string_view name,
                          std::string_view to, std::string_view text, int retries)
{
  channel_ = channel;
  to_ = to;
  retries_ = retries;
  attempts_ = 0;
  acked_ = false;
  ref_.clear();
  retry_.reset();
  secrets_ = secrets_of(settings);
  phase_ = Phase::Refuse;
  if (channel == Channel::Mqtt)
  {
    refusal_ = kDetailNoHttpsChannel;
    return;
  }
  refusal_ = kDetailCredentialsMissing;
  if (settings.channel != channel || !channel_ready(settings))
  {
    return;
  }
  std::optional<HttpRequest> request =
      channel == Channel::Szybkisms ? szybkisms_request(settings, text) : pushover_request(settings, name, text);
  if (request.has_value())
  {
    request_ = std::move(*request);
    request_.timeout_ms = kRequestTimeoutMs;
    phase_ = Phase::Begin;
  }
}

// See https_transport.h.
std::optional<SendResult> HttpTransport::poll(int64_t mono_ms, int64_t wall_ms, HttpPort &port)
{
  std::optional<SendResult> out;
  if (holder_ != Holder::None)
  {
    if (const std::optional<HttpOutcome> outcome = flight_outcome(mono_ms, port); outcome.has_value())
    {
      const Holder holder = std::exchange(holder_, Holder::None);
      // An outcome of a request whose SMS or check was replaced meanwhile is dropped.
      if (holder == Holder::Send && phase_ == Phase::InFlight)
      {
        out = attempt_ended(*outcome, mono_ms, wall_ms);
      }
      else if (holder == Holder::Check && check_phase_ == CheckPhase::InFlight)
      {
        check_ended(*outcome);
      }
    }
  }
  advance_check(mono_ms, port);
  if (holder_ == Holder::None && !out.has_value())
  {
    out = advance(mono_ms, wall_ms, port);
  }
  return out;
}

// See https_transport.h.
std::optional<HttpOutcome> HttpTransport::flight_outcome(int64_t mono_ms, HttpPort &port)
{
  std::optional<HttpOutcome> outcome = port.take();
  if (!outcome.has_value() && mono_ms >= flight_deadline_)
  {
    outcome = HttpOutcome{ HttpOutcome::Kind::Timeout, {}, {} };
  }
  return outcome;
}

// See https_transport.h.
bool HttpTransport::begin(const HttpRequest &request, Holder holder, int64_t mono_ms, int64_t grace_ms,
                          HttpPort &port)
{
  if (!port.begin(request))
  {
    return false;
  }
  holder_ = holder;
  flight_deadline_ = mono_ms + request.timeout_ms + grace_ms;
  return true;
}

// See https_transport.h.
void HttpTransport::advance_check(int64_t mono_ms, HttpPort &port)
{
  if (check_phase_ != CheckPhase::Begin && check_phase_ != CheckPhase::InFlight)
  {
    return;
  }
  const int64_t left = check_deadline_ - mono_ms - pass_margin_ms_;
  // At its deadline a check ends as Node's does; a request still in the port is dropped when it ends.
  if (mono_ms >= check_deadline_ || (check_phase_ == CheckPhase::Begin && holder_ == Holder::None && left <= 0))
  {
    check_ended(HttpOutcome{ HttpOutcome::Kind::Timeout, {}, {} });
    return;
  }
  if (check_phase_ != CheckPhase::Begin || holder_ != Holder::None)
  {
    return;
  }
  check_request_.timeout_ms = static_cast<uint32_t>(left);
  if (begin(check_request_, Holder::Check, mono_ms, pass_margin_ms_, port))
  {
    check_phase_ = CheckPhase::InFlight;
  }
  else
  {
    check_ended(not_started());
  }
}

// See https_transport.h.
std::optional<SendResult> HttpTransport::advance(int64_t mono_ms, int64_t wall_ms, HttpPort &port)
{
  switch (phase_)
  {
  case Phase::Refuse:
  {
    phase_ = Phase::Idle;
    ref_ = next_ref(wall_ms);
    return result(Outcome::ConfigError, kErrorRecipientMissing, refusal_, std::nullopt);
  }
  case Phase::RetryWait:
    if (mono_ms < retry_at_)
    {
      return std::nullopt;
    }
    phase_ = Phase::Begin;
    return advance(mono_ms, wall_ms, port);
  case Phase::Begin:
    ++attempts_;
    ref_ = next_ref(wall_ms);
    if (!begin(request_, Holder::Send, mono_ms, kPortGraceMs, port))
    {
      return attempt_ended(not_started(), mono_ms, wall_ms);
    }
    phase_ = Phase::InFlight;
    return std::nullopt;
  case Phase::Idle:
  case Phase::InFlight:
    break;
  }
  return std::nullopt;
}

// See https_transport.h.
std::optional<SendResult> HttpTransport::attempt_ended(const HttpOutcome &outcome, int64_t mono_ms, int64_t wall_ms)
{
  acked_ = acked_ || outcome.kind != HttpOutcome::Kind::NoConnection;
  if (outcome.kind == HttpOutcome::Kind::Timeout)
  {
    phase_ = Phase::Idle;
    return result(Outcome::Timeout, kErrorNoAnswer, redact(timeout_detail(request_.timeout_ms), secrets_),
                  std::nullopt);
  }
  if (outcome.kind == HttpOutcome::Kind::NoConnection)
  {
    return retry_or_end(result(Outcome::NoAck, kErrorNoConnection, redact(network_detail(outcome.detail), secrets_),
                               std::nullopt),
                        mono_ms);
  }
  const ReplyResult mapped = *reply_outcome(channel_, decoded(outcome.reply), secrets_);
  SendResult ended = result(mapped.outcome, mapped.error, mapped.detail, wall_ms);
  if (mapped.outcome == Outcome::Busy)
  {
    return retry_or_end(std::move(ended), mono_ms);
  }
  phase_ = Phase::Idle;
  return ended;
}

// See https_transport.h.
std::optional<SendResult> HttpTransport::retry_or_end(SendResult ended, int64_t mono_ms)
{
  if (attempts_ > retries_)
  {
    phase_ = Phase::Idle;
    return ended;
  }
  retry_ = Transport::RetryNote{ ended.ref, ended.outcome, ended.recipients.front().detail };
  phase_ = Phase::RetryWait;
  retry_at_ = mono_ms + kRetryDelayMs;
  return std::nullopt;
}

// See https_transport.h.
SendResult HttpTransport::result(Outcome outcome, const char *error, std::string detail,
                                 std::optional<int64_t> answered_ms) const
{
  SendResult out;
  out.ref = ref_;
  out.outcome = outcome;
  out.error = error;
  out.acked = acked_;
  out.attempts = attempts_;
  out.answered_ms = answered_ms;
  out.recipients.push_back(
      { to_, channel_name(channel_), outcome == Outcome::Sent ? "sent" : "failed", error, std::move(detail) });
  return out;
}

// See https_transport.h.
std::string HttpTransport::next_ref(int64_t wall_ms)
{
  ++counter_;
  return make_ref(ref_slug_, wall_ms, counter_);
}

// See https_transport.h.
std::optional<Transport::RetryNote> HttpTransport::take_retry()
{
  return std::exchange(retry_, std::nullopt);
}

// See https_transport.h.
void HttpTransport::start_check(Channel channel, const CheckFields &fields, const ChannelSettings &settings,
                                int64_t mono_ms)
{
  check_channel_ = channel;
  check_deadline_ = mono_ms + kCheckTimeoutMs;
  check_secrets_ = secrets_of(settings, &fields);
  check_result_.reset();
  check_phase_ = CheckPhase::Done;
  if (channel == Channel::Mqtt)
  {
    check_result_ = CheckResult{ false, kDetailNoHttpsChannel };
    return;
  }
  if (const char *missing = missing_credentials(channel, fields); *missing != '\0')
  {
    check_result_ = CheckResult{ false, missing };
    return;
  }
  check_request_ = *check_request(channel, fields);
  check_phase_ = CheckPhase::Begin;
}

// See https_transport.h.
void HttpTransport::check_ended(const HttpOutcome &outcome)
{
  check_phase_ = CheckPhase::Done;
  switch (outcome.kind)
  {
  case HttpOutcome::Kind::Reply:
    check_result_ = *check_detail(check_channel_, decoded(outcome.reply), check_secrets_);
    return;
  case HttpOutcome::Kind::Timeout:
    // Node's detail names the whole limit of the check, whatever part of it the request got.
    check_result_ = CheckResult{ false, redact(timeout_detail(kCheckTimeoutMs), check_secrets_) };
    return;
  case HttpOutcome::Kind::NoConnection:
    break;
  }
  check_result_ = CheckResult{ false, redact(network_detail(outcome.detail), check_secrets_) };
}

// See https_transport.h.
std::optional<CheckResult> HttpTransport::take_check()
{
  if (check_phase_ != CheckPhase::Done)
  {
    return std::nullopt;
  }
  check_phase_ = CheckPhase::Idle;
  return std::exchange(check_result_, std::nullopt);
}

} // namespace notify::https
