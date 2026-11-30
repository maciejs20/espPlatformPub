// The HTTPS channel hook of the notifier service (https_hook.h). The transport is polled once per pass; the result of
// a send is kept until the service polls the hook in the same pass.

#include "https_hook.h"

#include <initializer_list>
#include <utility>

#include "https_channels.h"

namespace notify::https
{

namespace
{

// FNV-1a 64 (http://www.isthe.com/chongo/tech/comp/fnv/): offset basis and prime of the 64-bit variant.
constexpr uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;

// Adds the length of `text` and its bytes to an FNV-1a 64 hash (the length keeps "ab"+"c" apart from "a"+"bc").
uint64_t fnv_add(uint64_t hash, std::string_view text)
{
  const std::string length = std::to_string(text.size()) + ":";
  for (const std::string_view part : { std::string_view(length), text })
  {
    for (const char c : part)
    {
      hash = (hash ^ static_cast<unsigned char>(c)) * kFnvPrime;
    }
  }
  return hash;
}

} // namespace

// See https_hook.h.
uint64_t channel_fingerprint(const ChannelSettings &settings)
{
  uint64_t hash = fnv_add(kFnvOffset, channel_name(settings.channel));
  if (settings.channel == Channel::Szybkisms)
  {
    const std::string type = std::to_string(settings.szybkisms_type);
    for (const std::string_view value : { std::string_view(settings.szybkisms_token),
                                          std::string_view(settings.szybkisms_number), std::string_view(type),
                                          std::string_view(settings.szybkisms_sender),
                                          std::string_view(settings.szybkisms_sandbox ? "1" : "0") })
    {
      hash = fnv_add(hash, value);
    }
  }
  else if (settings.channel == Channel::Pushover)
  {
    hash = fnv_add(fnv_add(hash, settings.pushover_token), settings.pushover_user);
  }
  return hash;
}

// See https_hook.h.
HttpsHook::HttpsHook(const Config &config, HttpPort &port)
    : port_(port), transport_(config.ref_slug, config.owner_pass_ms)
{
}

// See https_hook.h.
void HttpsHook::follow(const ChannelSettings &settings, std::string_view name)
{
  settings_ = settings;
  name_ = name;
  if ((gateway_down_ || backoff_until_ms_.has_value()) && channel_fingerprint(settings) != backoff_fingerprint_)
  {
    gateway_down_ = false;
    backoff_until_ms_.reset();
    backoff_fingerprint_ = 0;
  }
}

// See https_hook.h.
void HttpsHook::start_check(Channel channel, const CheckFields &fields, int64_t mono_ms)
{
  transport_.start_check(channel, fields, settings_, mono_ms);
}

// See https_hook.h.
std::optional<CheckResult> HttpsHook::take_check()
{
  return transport_.take_check();
}

// See https_hook.h.
std::optional<Transport::RetryNote> HttpsHook::take_retry()
{
  return transport_.take_retry();
}

// Active while the chosen channel is an HTTPS one (the service's settings are not read).
bool HttpsHook::active(const Settings &settings)
{
  static_cast<void>(settings);
  return settings_.channel != Channel::Mqtt;
}

// The name of the chosen channel.
const char *HttpsHook::name()
{
  return channel_name(settings_.channel);
}

// Starts a message on the transport; an alert while the backoff runs is held (its result waits for poll()).
bool HttpsHook::start(const Message &message, std::string_view ref, int64_t mono_ms)
{
  static_cast<void>(ref);
  expire(mono_ms);
  ended_.reset();
  if (!message.test && backoff_until_ms_.has_value())
  {
    SendResult held;
    held.outcome = Outcome::NoAck;
    held.error = kErrorNoConnection;
    ended_ = std::move(held);
    return true;
  }
  // The transport takes the settings now; a later change of them ends a backoff this send starts.
  send_fingerprint_ = channel_fingerprint(settings_);
  sending_ = true;
  transport_.start(settings_.channel, settings_, name_, message.recipient, message.text);
  return true;
}

// The result of the running message, once.
std::optional<SendResult> HttpsHook::poll(int64_t mono_ms)
{
  static_cast<void>(mono_ms);
  return std::exchange(ended_, std::nullopt);
}

// Advances the transport (the send and the check) and records the gateway state of a send that ended.
void HttpsHook::pass(int64_t mono_ms, int64_t wall_ms)
{
  expire(mono_ms);
  std::optional<SendResult> result = transport_.poll(mono_ms, wall_ms, port_);
  if (!result.has_value() || !sending_)
  {
    return;
  }
  sending_ = false;
  record(*result, send_fingerprint_, mono_ms, wall_ms);
  // Settings changed while the send ran: the gateway state of the old settings does not hold for the new ones.
  follow(settings_, name_);
  ended_ = std::move(result);
}

// Configured and no backoff running.
bool HttpsHook::ready(int64_t mono_ms)
{
  expire(mono_ms);
  return channel_ready(settings_) && !backoff_until_ms_.has_value();
}

// Whether the chosen channel has its credentials.
bool HttpsHook::configured()
{
  return channel_ready(settings_);
}

// `channel`, `gatewayDown` and `backoffUntilMs` (epoch ms of the backoff end, null when none runs).
void HttpsHook::path_json(JsonObject path)
{
  path["channel"] = name();
  path["gatewayDown"] = gateway_down_;
  if (backoff_until_ms_.has_value())
  {
    path["backoffUntilMs"] = backoff_until_wall_ms_;
  }
  else
  {
    path["backoffUntilMs"] = nullptr;
  }
}

// `gatewayDown` while the gateway is down.
void HttpsHook::warnings(JsonArray out)
{
  if (gateway_down_)
  {
    out.add<JsonObject>()["code"] = "gatewayDown";
  }
}

// See https_hook.h.
void HttpsHook::expire(int64_t mono_ms)
{
  if (backoff_until_ms_.has_value() && mono_ms >= *backoff_until_ms_)
  {
    backoff_until_ms_.reset();
  }
  if (!gateway_down_ && !backoff_until_ms_.has_value())
  {
    backoff_fingerprint_ = 0;
  }
}

// See https_hook.h.
void HttpsHook::record(const SendResult &result, uint64_t fingerprint, int64_t mono_ms, int64_t wall_ms)
{
  switch (result.outcome)
  {
  case Outcome::Sent:
    gateway_down_ = false;
    backoff_until_ms_.reset();
    backoff_fingerprint_ = 0;
    break;
  case Outcome::NoAck:
  case Outcome::Busy:
  case Outcome::Timeout:
    gateway_down_ = true;
    backoff_until_ms_ = mono_ms + kBackoffMs;
    backoff_until_wall_ms_ = wall_ms + kBackoffMs;
    backoff_fingerprint_ = fingerprint;
    break;
  case Outcome::ConfigError:
  case Outcome::NotSent:
    break;
  }
}

} // namespace notify::https
