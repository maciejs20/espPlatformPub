#pragma once

// MQTT transport of the fault notifier (sms-alerts.md §Transport): one message at a time with QoS 1 and retain false
// on the send topic of the product's contract, the generic notification `<prefix>/notify` (exactly `{ref, name, kind,
// severity, to, text, faults, more, ts}`) or the zteBridge order on the fixed `/internet/mc889/sms/send` (exactly
// `{to, text, ref}`, the prefix ignored, op. 2026-12-01). The
// contract is data (ContractSpec), so a product links only its own payload function. Without an awaited answer the
// broker's acknowledgement means sent; with it the answer `{ref, ok, error?, detail?, recipients?}` is matched by `ref`
// on the answer topic within 90 s. A retry 60 s later only on `busy` or a missing broker acknowledgement (10 s), at
// most 3 retries, no retry on a configuration error, `notSent` or a timeout. The MQTT client, its acknowledgement and
// both clocks are injected, so the state machine runs on the host. One owner task; not thread-safe.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "notify_config.h"
#include "notify_policy.h"

namespace notify
{

// Wait for the receiver's answer: an SMS gateway receiver may wait 60 s for its modem; 30 s margin
// (sms-alerts.md §Transport: at most 90 s; ANSWER_TIMEOUT_MS of the Node transport, op. 2026-11-20).
inline constexpr int64_t kAnswerTimeoutMs = 90000;
// Delay before a retry and the most retries (sms-alerts.md §Transport, core §1 bounded retries).
inline constexpr int64_t kRetryDelayMs = 60000;
inline constexpr int kMaxRetries = 3;
// Wait for the broker's PUBACK: a LAN broker answers in milliseconds; 10 s separates a lost connection from a slow
// one (ACK_TIMEOUT_MS of the Node transport).
inline constexpr int64_t kAckTimeoutMs = 10000;
// Longest kept text of an answer field in UTF-16 units (error codes and details are short status texts; the Node
// transport's limit).
inline constexpr std::size_t kFieldMax = 200;
// Longest correlation id (sms-alerts.md §Transport: `<slug>-<epoch ms>-<n>`, at most 64 characters).
inline constexpr std::size_t kRefMax = 64;

// What a payload function needs.
struct PayloadInput
{
  std::string_view ref;
  std::string_view name; // the product name of the settings
  const Message &message;
  int64_t wall_ms = 0;    // epoch ms of `ts`
  uint8_t faults_max = 0; // faults listed in a generic message
};

// One MQTT contract: its topics (levels under the prefix, or whole fixed topics), whether the answer is always
// awaited, and the payload.
struct ContractSpec
{
  const char *send_topic;
  const char *answer_topic;
  bool answer_always; // the receiver always answers (zteBridge); else only with Settings::await_answer
  bool prefixed;      // the topics go under the prefix setting (generic); else they are fixed (zteBridge)
  std::string (*payload)(const PayloadInput &);
};

// The generic notification: exactly `{ref, name, kind, severity, to, text, faults, more, ts}` in that order; `kind`
// fault, recovery or test, `severity` the highest ('' for a test), `to` the recipient ('' without one), at most
// `faults_max` faults `{code, severity, text, source, since}` (`since` ISO UTC), `more` the rest, `ts` ISO UTC.
std::string notify_payload(const PayloadInput &input);
// The zteBridge order: exactly `{"to":…,"text":…,"ref":…}` (notify_zte.cpp).
std::string order_payload(const PayloadInput &input);

// The zteBridge order format (op. 2026-11-26, Z-983): every zteBridge literal of the notifier lives in
// notify_zte.cpp, which an image links only through a reference to kZteFormat (Config::zte of a private build).
struct ZteFormat
{
  const ContractSpec *spec;  // fixed `/internet/mc889/sms/send`, the order payload, the answer on the fixed
                             // `/internet/mc889/sms/sent` always
  const char *topic_text;    // the fixed order topic the page shows instead of the prefix field
  const char *name;          // the JSON value of the format setting, `zte`
  const char *label;         // the page's option text of the zteBridge order
  const char *generic_label; // the page's option text of the generic notification
  const char *refusal;       // refusal of a format value that is neither `generic` nor `zte`
};
extern const ZteFormat kZteFormat;

// The spec of a contract: the zteBridge order's spec for ZteOrder with `zte` set, else the generic notification.
const ContractSpec &contract_spec(Contract contract, const ZteFormat *zte);

// The topic a message of `spec` is published on: `prefix` + the spec's send level, or the fixed send topic.
std::string send_topic(const ContractSpec &spec, std::string_view prefix);
// The topic the runtime subscribes to for the answers: `prefix` + the spec's answer level, or the fixed answer topic.
std::string answer_topic(const ContractSpec &spec, std::string_view prefix);
// Whether an incoming MQTT message on `topic` is a notifier answer: a topic ending in the generic answer level
// `/notify/result`, or the fixed zteBridge answer topic when `zte` is set. Constants only, so any task (also the MQTT
// client's event handler) may call it; a product routes such messages to the notifier, not to its own inputs.
bool is_answer_topic(std::string_view topic, const ZteFormat *zte);
// Correlation id `<slug>-<wall ms>-<n>`, cut to kRefMax characters.
std::string make_ref(std::string_view slug, int64_t wall_ms, uint32_t n);

// A recipient entry of a zteBridge answer (never its phone number).
struct AnswerRecipient
{
  std::string id;
  std::string channel; // channel of the recipient
  std::string status;  // sent, failed, unconfirmed, rejected
  std::string hint;    // reason code
  std::string detail;  // gateway report
};

// A validated answer of the receiver.
struct Answer
{
  std::string ref;
  bool ok = false;
  std::string error;  // "" when none
  std::string detail; // "" when none
  std::vector<AnswerRecipient> recipients;
};

// Final outcome of one message.
enum class Outcome : uint8_t
{
  Sent,
  ConfigError,
  NotSent,
  Timeout,
  Busy,
  NoAck,
};

// Result of one message.
struct SendResult
{
  std::string ref; // correlation id of the last attempt
  Outcome outcome = Outcome::NoAck;
  std::string error;  // error code of the receiver, "" when none
  std::string detail; // detail of the answer, "" when none
  std::vector<AnswerRecipient> recipients;
  bool acked = false; // the broker acknowledged an attempt: the message counts against the caps
  int attempts = 0;
  std::optional<int64_t> answered_ms; // epoch ms of the answer
};

// The MQTT side the transport uses.
class Port
{
public:
  virtual ~Port() = default;
  // Queues a QoS 1, retain false message; the message id, or a negative value when refused.
  virtual int publish(std::string_view topic, std::string_view payload) = 0;
  // Whether the broker acknowledged message `id`.
  virtual bool acked(int id) = 0;
};

// The answer in a payload, or nothing when it is not one: JSON object with a text `ref` and a boolean `ok`; `error`,
// `detail` and the `recipients` fields cut to kFieldMax ('' for anything but text); a recipient's `number` is never
// read.
std::optional<Answer> parse_answer(std::string_view payload);
// Outcome of an answer: busy, a configuration error (unknownRecipient, sendDisabled, invalidOrder, emptyText,
// textTooLong), sent (ok) or not sent.
Outcome answer_outcome(const Answer &answer);
// Name of an outcome in JSON: sent, configError, notSent, timeout, busy, noAck.
const char *outcome_name(Outcome outcome);

// One message at a time: start() it, then poll() it every pass until it returns the result.
class Transport
{
public:
  // A retry the owner logs: the ref of the attempt that failed and why (busy or no acknowledgement, with the detail
  // of an HTTPS attempt).
  struct RetryNote
  {
    std::string ref;
    Outcome outcome = Outcome::NoAck;
    std::string detail; // the cleaned detail of an HTTPS attempt; "" for MQTT
  };

  // Binds the ref slug and the faults listed in a generic message.
  Transport(std::string_view ref_slug, uint8_t faults_max);
  // Starts `message` under `spec` (the contract of the settings when it starts) with `name`; `await_answer` =
  // Settings::await_answer (the spec may await the answer always); any message still running is dropped.
  // `retries` = most retries.
  void start(const ContractSpec &spec, const Message &message, std::string_view name, bool await_answer,
             int retries = kMaxRetries);
  // Advances the message: publishes, waits for the acknowledgement and the answer, retries. `mono_ms` is a monotonic
  // clock for the timeouts, `wall_ms` the epoch time of refs and answers; `connected` = the broker connection is up.
  // Returns the result once, when the message ends.
  std::optional<SendResult> poll(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix, Port &port);
  // Hands over an answer; one for another ref (another sender, an old attempt) is ignored.
  void on_answer(const Answer &answer, int64_t wall_ms);
  // The retry of the last poll(), once.
  std::optional<RetryNote> take_retry();

private:
  enum class Phase : uint8_t
  {
    Idle,
    Publish,
    AwaitAck,
    AwaitAnswer,
    RetryWait,
  };

  // An attempt failed with `outcome` (busy or noAck): a retry later, or the end after the last one.
  std::optional<SendResult> attempt_failed(Outcome outcome, int64_t mono_ms);
  // The end of the message with `outcome`.
  SendResult finish(Outcome outcome);
  // The publish step of an attempt.
  std::optional<SendResult> publish(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix,
                                    Port &port);
  // The acknowledgement step.
  std::optional<SendResult> await_ack(int64_t mono_ms, Port &port);
  // The answer step: evaluates an answer that arrived, else the timeout.
  std::optional<SendResult> evaluate(int64_t mono_ms);

  const ContractSpec *spec_ = &contract_spec(Contract::Generic, nullptr);
  std::string ref_slug_;
  uint8_t faults_max_;
  Phase phase_ = Phase::Idle;
  Message message_;
  std::string name_;
  bool await_answer_ = false;
  std::string ref_;
  int retries_ = kMaxRetries;
  int attempts_ = 0;
  bool acked_ = false;
  int message_id_ = -1;
  int64_t deadline_ = 0;
  uint32_t counter_ = 0;
  std::optional<Answer> answer_;
  int64_t answered_ms_ = 0;
  std::optional<RetryNote> retry_;
};

} // namespace notify
