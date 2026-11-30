#pragma once

// HTTPS transport of the notification channels szybkisms.pl and Pushover, port of the Node HTTPS transport: one request
// per attempt built by https_channels, the reply mapped to the SendResult of the MQTT transport (the Node outcome
// table), a retry after kRetryDelayMs only on `busy` and `noAck` (at most kMaxRetries), no retry after `timeout` or a
// configuration fault, and the connection check of the settings page. Every detail is cleaned of the configured secrets
// and the number of the settings snapshot taken when the SMS or the check started (a later change of the settings must
// not stop the redaction of what this call sent). The HTTPS client is an injected HttpPort and both clocks are passed
// in, so the state machine runs on the host. One owner task (the notifier's owner task on the device); not thread-safe.
// The port contract (implemented by the HTTPS task of the device): - begin() starts one request with its limit
// `request.timeout_ms` and drops an outcome not taken yet; it returns false when it cannot start one now (busy, no
// memory, task not running), which the transport counts as an attempt without connection (`noAck`, retried). - take()
// returns the outcome of the request begun last, once, and nothing while it runs: Reply with the status and the body
// bytes as received (the port reads at most kReplyMax + 1 bytes, so a longer body reads as not JSON; a leading byte
// order mark is dropped here, as fetch `.text()` drops it), NoConnection when name lookup, TCP connect or TLS failed
// (the request never left; a short reason in `detail`), Timeout when no complete reply came within the limit. - The
// transport keeps one request in flight; when the port stays silent kPortGraceMs past the limit it counts a Timeout
// itself and does not take that request's outcome any more.  The connection check (the check route of the notifier):
// start_check() takes the form's credentials, the stored settings and the time; its result comes from take_check()
// after a later poll() (the next one when no request is needed: the MQTT channel or missing credentials). The check
// ends kCheckTimeoutMs after its start, as Node's: its request gets the time left minus the pass margin (and that
// margin as its grace), and a check still waiting for the port at its deadline (an SMS request in flight) ends with
// Node's timeout detail without a request. An SMS waits for a check's request, at most until the check's deadline. A
// new check replaces one that has not ended; the result of the old one is dropped.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "https_channels.h"
#include "https_settings.h"
#include "notify_transport.h"

namespace notify::https
{

// Wait for the reply of a send request (zteBridge `szybkisms.timeoutMs` default, REQUEST_TIMEOUT_MS of the
// Node HTTPS transport).
inline constexpr uint32_t kRequestTimeoutMs = 15000;
// Total limit of the connection check (CHECK_TIMEOUT_MS of the Node HTTPS transport, op. 2026-11-13).
inline constexpr uint32_t kCheckTimeoutMs = 8000;
// Wait past a request's own limit before the transport stops waiting for the port: the HTTPS task ends a request at
// its limit and needs a pass to hand the outcome over; 5 s also covers a TLS close that blocks briefly. Only a hung
// port reaches it.
inline constexpr int64_t kPortGraceMs = 5000;
// Detail of an attempt the port did not start (begin() false): the request never left.
inline constexpr const char *kDetailNotStarted = "request not started";

// What one request came to.
struct HttpOutcome
{
  enum class Kind : uint8_t
  {
    Reply,        // an HTTP reply: `reply`
    NoConnection, // name lookup, TCP connect or TLS failed: the request never left; why in `detail`
    Timeout,      // the request left, no complete reply within its limit
  };
  Kind kind = Kind::NoConnection;
  HttpReply reply;
  std::string detail; // NoConnection: a short reason of the client (redacted by the transport)
};

// The HTTPS client the transport uses (contract in the file header).
class HttpPort
{
public:
  virtual ~HttpPort() = default;
  // Starts one request; false when it cannot start one now.
  virtual bool begin(const HttpRequest &request) = 0;
  // The outcome of the request begun last, once; nothing while it runs.
  virtual std::optional<HttpOutcome> take() = 0;
};

// `timeout after <s> s` of a request limit (the timeout text of _fetch of http-transport.js): the detail of a request
// or check that got no complete reply within `limit_ms`, also the answer of the check route when the service did
// not end the check in time.
std::string timeout_detail(uint32_t limit_ms);

// The secrets a detail must never carry (the values of _redact): the three secrets of `settings` and of `fields`
// (when given), the number of `settings` as `+48` + 9 digits and as its 9 digits when the policy allows it, and the
// stored text; empty ones left out.
std::vector<std::string> secrets_of(const ChannelSettings &settings, const CheckFields *fields = nullptr);

// One SMS at a time over an HTTPS channel: start() it, then poll() it every pass until it returns the result; and the
// connection check through the same port.
class HttpTransport
{
public:
  // Binds the slug of the correlation ids (Config::ref_slug) and the margin of a check before its deadline: the owner
  // polls once per pass (Config::owner_pass_ms), so the port's outcome of a request that ends this long before the
  // deadline is taken by then.
  HttpTransport(std::string_view ref_slug, uint32_t pass_margin_ms);
  // Starts an SMS on `channel` with the snapshot of `settings` (whose channel is `channel`; the service refuses a
  // changed channel before) and the product `name` (the Pushover title); any SMS still running is dropped. `to` is the
  // recipient id of the result (the channel's name), `retries` the most retries. Without the channel's credentials, or
  // for the MQTT channel, the next poll() ends it as `configError` `recipientMissing` without a request (acked false).
  void start(Channel channel, const ChannelSettings &settings, std::string_view name, std::string_view to,
             std::string_view text, int retries = kMaxRetries);
  // Advances the SMS and the check: begins requests, takes outcomes, waits before a retry. `mono_ms` is a monotonic
  // clock for the limits and the retry delay, `wall_ms` the epoch time of refs and replies. Returns the result of the
  // SMS once, when it ends.
  std::optional<SendResult> poll(int64_t mono_ms, int64_t wall_ms, HttpPort &port);
  // The retry of the last poll(), once (ref, outcome and the cleaned detail of the failed attempt).
  std::optional<Transport::RetryNote> take_retry();
  // Starts a connection check of `channel` at `mono_ms` with the form's credentials `fields` (copied) and the stored
  // `settings` (their secrets are redacted too): one request of check_request, never an SMS, no retry, ended by
  // kCheckTimeoutMs after `mono_ms`.
  void start_check(Channel channel, const CheckFields &fields, const ChannelSettings &settings, int64_t mono_ms);
  // The result of the check, once: success with the credit or device count, or the reason; never a secret.
  std::optional<CheckResult> take_check();

private:
  enum class Phase : uint8_t
  {
    Idle,
    Refuse,    // ends at the next poll without a request
    Begin,     // the next attempt begins when the port is free
    InFlight,  // the request of this SMS is in the port
    RetryWait, // waits kRetryDelayMs before the next attempt
  };
  enum class CheckPhase : uint8_t
  {
    Idle,
    Done,     // the result waits in check_result_
    Begin,    // the request begins when the port is free
    InFlight, // the request of the check is in the port
  };
  enum class Holder : uint8_t
  {
    None,
    Send,
    Check,
  };

  // The outcome of the request in flight, or a Timeout once the port stayed silent past the limit and kPortGraceMs.
  std::optional<HttpOutcome> flight_outcome(int64_t mono_ms, HttpPort &port);
  // Begins `request` for `holder`, waited for until its limit and `grace_ms`; false when the port refused it.
  bool begin(const HttpRequest &request, Holder holder, int64_t mono_ms, int64_t grace_ms, HttpPort &port);
  // Advances the check: its deadline, then its request when the port is free.
  void advance_check(int64_t mono_ms, HttpPort &port);
  // Advances the SMS while the port is free: the refusal, the retry delay, the next attempt.
  std::optional<SendResult> advance(int64_t mono_ms, int64_t wall_ms, HttpPort &port);
  // An attempt of the SMS came to `outcome`: the result, a retry, or the end.
  std::optional<SendResult> attempt_ended(const HttpOutcome &outcome, int64_t mono_ms, int64_t wall_ms);
  // The check request came to `outcome`.
  void check_ended(const HttpOutcome &outcome);
  // A retry after kRetryDelayMs while attempts remain, else the end with `result`.
  std::optional<SendResult> retry_or_end(SendResult result, int64_t mono_ms);
  // The result of the current SMS with these parts (one recipient entry: the id, channel, status, hint, detail).
  SendResult result(Outcome outcome, const char *error, std::string detail, std::optional<int64_t> answered_ms) const;
  // Next correlation id `<slug>-<epoch ms>-<n>`.
  std::string next_ref(int64_t wall_ms);

  std::string ref_slug_;
  uint32_t pass_margin_ms_;
  Phase phase_ = Phase::Idle;
  Channel channel_ = Channel::Mqtt;
  std::string to_;
  std::string refusal_; // detail of a refusal without request
  HttpRequest request_;
  std::vector<std::string> secrets_;
  std::string ref_;
  int retries_ = kMaxRetries;
  int attempts_ = 0;
  bool acked_ = false;
  int64_t retry_at_ = 0;
  uint32_t counter_ = 0;
  std::optional<Transport::RetryNote> retry_;
  CheckPhase check_phase_ = CheckPhase::Idle;
  Channel check_channel_ = Channel::Mqtt;
  HttpRequest check_request_;
  std::vector<std::string> check_secrets_;
  std::optional<CheckResult> check_result_;
  int64_t check_deadline_ = 0;
  Holder holder_ = Holder::None;
  int64_t flight_deadline_ = 0;
};

} // namespace notify::https
