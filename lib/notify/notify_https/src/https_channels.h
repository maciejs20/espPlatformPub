#pragma once

// HTTPS notification channels (sms-alerts.md §Transport), port of the Node channels module and of the reply redaction
// of the Node HTTPS transport: the requests that send one SMS through szybkisms.pl or one message through Pushover, the
// request of the connection check, the mapping of an HTTP reply to an outcome (the Node outcome table), the details of
// a check, the readiness of the chosen channel and the redaction of a reply. The HTTPS transport (https_transport.h)
// sends the requests (limits, retries) and the hook keeps the backoff; this file only builds the requests and reads the
// answers, and neither the number, the tokens nor the user key ever appear in a detail. Request bodies are
// byte-identical to Node's JSON.stringify of the same input (key order as Node builds them) and every result is checked
// against Node by test_notify_https_channels. A builder or reader returns nothing for a channel without an HTTPS
// request (the MQTT channel), which Node reports as a UsageError: the service picks the transport first. Pure functions
// on values: any task, the caller owns its copies.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "https_settings.h"
#include "notify_transport.h"

namespace notify::https
{

// Error codes of ReplyResult::error, the same strings as Node.
inline constexpr const char *kErrorGatewayRejected = "gatewayRejected";
inline constexpr const char *kErrorUnauthorized = "unauthorized";
inline constexpr const char *kErrorHttp = "http";
inline constexpr const char *kErrorBadResponse = "badResponse";
inline constexpr const char *kErrorRateLimited = "rateLimited";
// Error codes the HTTPS transport itself sets, where this library sees no reply: no connection (outcome
// NoAck), request sent but no answer within 15 s (Timeout), credentials missing or number refused before a request
// (ConfigError).
inline constexpr const char *kErrorNoConnection = "noConnection";
inline constexpr const char *kErrorNoAnswer = "noAnswer";
inline constexpr const char *kErrorRecipientMissing = "recipientMissing";

// Longest reply body read, in bytes. Real replies are under 1 KB; a longer one is refused as not JSON (Node's
// outcome for a 200 answer that is not JSON: `badResponse`, "answer is not JSON"), so a hostile body cannot exhaust
// the heap. Also see json::kMaxValues.
inline constexpr std::size_t kReplyMax = 4096;
// Longest detail in UTF-16 units: a short status line for the page and the log, not a copy of a gateway answer.
inline constexpr std::size_t kDetailMax = 200;

// HTTP method of a request.
enum class HttpMethod : uint8_t
{
  Get,
  Post,
};

// One request header.
struct Header
{
  std::string name;
  std::string value;
};

// A request ready for the HTTPS client; headers in Node's order. The builders leave `timeout_ms` 0 and the HTTPS
// transport sets it (kRequestTimeoutMs for a send, kCheckTimeoutMs for a check, https_transport.h).
struct HttpRequest
{
  HttpMethod method = HttpMethod::Get;
  std::string url;
  std::vector<Header> headers;
  std::string body;        // "" for GET
  uint32_t timeout_ms = 0; // limit of the whole exchange (DNS, connect, TLS, request, reply)
};

// The reply of a gateway as the service read it.
struct HttpReply
{
  int status = 0;
  std::string body; // "" when none
};

// What an HTTP reply decides of a send: Sent, ConfigError, NotSent or Busy (NoAck and Timeout come from the service,
// which sees no reply then), the error code (one of the kError* above, "" when none, static text) and a short detail
// without number, token or key.
struct ReplyResult
{
  Outcome outcome = Outcome::NotSent;
  const char *error = "";
  std::string detail;
};

// Result of a connection check: success with the credit (`<credit> <currency>`) or the Pushover device count, or the
// reason; never a secret.
struct CheckResult
{
  bool ok = false;
  std::string detail;
};

// The credentials of a connection check as they are in the form now (not necessarily saved).
struct CheckFields
{
  std::string_view szybkisms_token;
  bool szybkisms_sandbox = false;
  std::string_view pushover_token;
  std::string_view pushover_user;
};

// Request that sends one SMS through szybkisms.pl: POST `/messages/sms` (sandbox `/rest-sandbox`), Bearer token,
// body {recipients, message, type, unicode:false[, sender]}. The number is checked again here (check_number); nothing
// when it is refused, which the service treats as a configuration error (`recipientMissing`, readiness first).
std::optional<HttpRequest> szybkisms_request(const ChannelSettings &settings, std::string_view text);
// Request that sends one message through Pushover: POST `/1/messages.json`, body {token, user, message,
// title:<name>, priority:0}; `name` is the product name of the notifier settings.
HttpRequest pushover_request(const ChannelSettings &settings, std::string_view name, std::string_view text);
// Request of the connection check: `GET /account` (szybkisms.pl) or `POST /1/users/validate.json` (Pushover); it never
// sends a message. Nothing for the MQTT channel.
std::optional<HttpRequest> check_request(Channel channel, const CheckFields &fields);
// Maps the HTTP reply of a send request to its outcome. Nothing for the MQTT channel.
std::optional<ReplyResult> reply_outcome(Channel channel, const HttpReply &reply);
// Result of the connection check from the reply of check_request. Nothing for the MQTT channel.
std::optional<CheckResult> check_detail(Channel channel, const HttpReply &reply);
// Replaces every one of `secrets` in `text` with `***`, one after another, longest first, whatever their length; an
// empty one is skipped (_redact of http-transport.js). The HTTPS transport passes the configured secrets and the
// number forms of the settings of the call in flight.
std::string redact(std::string_view text, std::vector<std::string> secrets);
// reply_outcome as the HTTPS transport reads a reply (_mapReply of http-transport.js): outcome and error decided on the
// raw body, so a short secret cannot change them; the detail from the body with every secret replaced (in the string
// values of a JSON body, never its keys; in the whole text of another body), or the error code (the outcome name when
// there is none) when the replacement changed the decision. Nothing for the MQTT channel.
std::optional<ReplyResult> reply_outcome(Channel channel, const HttpReply &reply,
                                         const std::vector<std::string> &secrets);
// check_detail with `ok` decided on the raw body and the detail from the body with every secret replaced, or
// `HTTP <status>` when the replacement changed `ok` (_checkReply of http-transport.js). Nothing for the MQTT channel.
std::optional<CheckResult> check_detail(Channel channel, const HttpReply &reply,
                                        const std::vector<std::string> &secrets);
// A network error text as a detail (errorText of http-transport.js): white space folded to one space, trimmed, at most
// kDetailMax UTF-16 units. The caller redacts it.
std::string network_detail(std::string_view text);
// Whether the chosen channel has its credentials: the MQTT channel always (its recipients are checked by the policy),
// szybkisms.pl a token and a number the policy allows, Pushover a token and a user key.
bool channel_ready(const ChannelSettings &settings);

// The host of an https URL, empty when the URL is not one.
std::string_view host_of(std::string_view url);
// Milliseconds left from `now` until `deadline`, 0 when it has passed.
constexpr uint32_t left_until(int64_t deadline, int64_t now)
{
  return deadline > now ? static_cast<uint32_t>(deadline - now) : 0;
}
// What a write result asks for: nothing (sent or failed), wait until readable, or wait until writable.
enum class WriteAgain : uint8_t
{
  None,
  Read,
  Write,
};
// The step after a TLS write that returned `written`: 0 (the socket was not writable in time) or `want_write` → Write,
// `want_read` → Read (the codes of the TLS layer of a non-blocking socket), anything else → None.
constexpr WriteAgain want_again(int written, int want_read, int want_write)
{
  if (written == 0 || written == want_write)
  {
    return WriteAgain::Write;
  }
  return written == want_read ? WriteAgain::Read : WriteAgain::None;
}

} // namespace notify::https
