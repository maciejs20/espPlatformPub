#pragma once

// The HTTPS channels as the direct channel of the notifier service (ChannelHook of notify_service.h), port of the
// HTTPS part of the Node alerts service: active while the chosen channel is szybkisms.pl or Pushover; sends each
// message through HttpTransport over the product's HttpPort; keeps in memory only whether the gateway is down and the
// backoff of kBackoffMs after `noAck`, `busy` after its retries or `timeout` (a sent message ends both; a change of
// the channel settings, seen by their fingerprint, clears both); holds an alert that starts while the backoff runs
// (`noAck` `noConnection`, refunded by the service, the backoff end unchanged; the test message is exempt); runs the
// connection check of the settings page. The settings of the channel come from follow(), before each step. One owner
// task (the notifier's); not thread-safe.

#include <cstdint>
#include <optional>
#include <string>

#include "https_settings.h"
#include "https_transport.h"
#include "notify_config.h"
#include "notify_service.h"

namespace notify::https
{

// Backoff of an HTTPS channel after `noAck`, `busy` after its retries or `timeout`: during an internet outage one
// attempt per 15 minutes instead of one per message (operator call 2026-11-13).
inline constexpr int64_t kBackoffMs = 15 * 60 * 1000;

// Fingerprint of the channel and its settings (FNV-1a 64 of the channel name and each channel key's value of that
// channel, length prefixed), kept beside the backoff to see whether the settings changed since the send that started
// it; compared only, never shown or stored.
uint64_t channel_fingerprint(const ChannelSettings &settings);

// The HTTPS channel hook of one product configuration.
class HttpsHook : public ChannelHook
{
public:
  // Binds the ref slug and owner pass of `config` and the HTTPS client `port`, which outlives the hook.
  HttpsHook(const Config &config, HttpPort &port);
  // Takes the channel settings and the product name (the Pushover title); a fingerprint change clears `gatewayDown`
  // and ends the backoff.
  void follow(const ChannelSettings &settings, std::string_view name);
  // Starts a connection check (HttpTransport::start_check) with the form's credentials over the followed settings.
  void start_check(Channel channel, const CheckFields &fields, int64_t mono_ms);
  // The result of the check, once.
  std::optional<CheckResult> take_check();
  // The retry of the last pass, once (the owner logs it).
  std::optional<Transport::RetryNote> take_retry();
  // Whether the gateway is down (since the last failed send; until a sent message or a settings change).
  bool gateway_down() const
  {
    return gateway_down_;
  }

  // Active while the chosen channel is szybkisms.pl or Pushover.
  bool active(const Settings &settings) override;
  // The chosen channel's name (szybkisms, pushover; mqtt when inactive).
  const char *name() override;
  // Starts a message (the service's `ref` is not used: the transport makes one per attempt); always true.
  bool start(const Message &message, std::string_view ref, int64_t mono_ms) override;
  // The result of the running message, once, after the pass that ended it.
  std::optional<SendResult> poll(int64_t mono_ms) override;
  // Advances the transport: the running send and the connection check.
  void pass(int64_t mono_ms, int64_t wall_ms) override;
  // Configured and no backoff running.
  bool ready(int64_t mono_ms) override;
  // The chosen channel has its credentials (channel_ready).
  bool configured() override;
  // Adds `channel`, `gatewayDown` and `backoffUntilMs` (epoch ms, null when no backoff runs).
  void path_json(JsonObject path) override;
  // Adds `gatewayDown` while the gateway is down.
  void warnings(JsonArray out) override;

private:
  // Ends a backoff whose time is over at `mono_ms` (`gatewayDown` stays until a message is sent).
  void expire(int64_t mono_ms);
  // The gateway state after the result of a send whose settings had `fingerprint`.
  void record(const SendResult &result, uint64_t fingerprint, int64_t mono_ms, int64_t wall_ms);

  HttpPort &port_;
  HttpTransport transport_;
  ChannelSettings settings_;
  std::string name_;
  bool gateway_down_ = false;
  std::optional<int64_t> backoff_until_ms_;
  int64_t backoff_until_wall_ms_ = 0;
  uint64_t backoff_fingerprint_ = 0;
  uint64_t send_fingerprint_ = 0;       // fingerprint of the settings the running send started with
  bool sending_ = false;                // a send of this hook runs in the transport
  std::optional<SendResult> ended_;     // the result of the running message, handed out by poll()
};

} // namespace notify::https
