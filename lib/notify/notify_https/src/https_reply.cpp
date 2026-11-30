// Replies of the HTTPS channels (https_channels.h): the outcome table of a send, the detail of a connection check and
// the redaction of a reply.

#include "https_channels.h"

#include <algorithm>
#include <cmath>

#include "https_reply_text.h"
#include "utf8.h"

namespace notify::https
{

namespace
{

using detail::clean;
using detail::fold_spaces;
using detail::kRedacted;
using detail::is_one;
using detail::js_string;
using detail::number_of;
using detail::parse_reply;
using detail::reasons_of;
using detail::truthy;

// szybkisms.pl status of a refused message (zteBridge `src/gateway/szybkisms.js`, fact F-08).
constexpr std::string_view kSzybkismsStatusRejected = "REJECTED";
// HTTP statuses of the outcome table (Node HTTPS transport).
constexpr int kHttpOk = 200;
constexpr int kHttpUnauthorized = 401;
constexpr int kHttpForbidden = 403;
constexpr int kHttpRateLimited = 429;
constexpr int kHttpClientErrorMin = 400;
constexpr int kHttpServerErrorMin = 500;

// Refusal reasons of a parsed Pushover body; szybkisms.pl bodies are not read for reasons.
std::string refusal_reasons(Channel channel, const std::optional<json::Value> &parsed)
{
  if (channel != Channel::Pushover)
  {
    return "";
  }
  return parsed && truthy(*parsed) ? reasons_of(*parsed) : "";
}

// `HTTP <status>` or `HTTP <status>: <reasons>`.
std::string http_detail(int status, const std::string &reasons)
{
  const std::string line = "HTTP " + std::to_string(status);
  return reasons.empty() ? line : line + ": " + reasons;
}

// Outcome of a reply that is not HTTP 200.
ReplyResult failure_outcome(int status, const std::string &reasons)
{
  ReplyResult result;
  result.detail = http_detail(status, reasons);
  if (status == kHttpUnauthorized || status == kHttpForbidden)
  {
    result.outcome = Outcome::ConfigError;
    result.error = kErrorUnauthorized;
  }
  else if (status == kHttpRateLimited)
  {
    result.outcome = Outcome::Busy;
    result.error = kErrorRateLimited;
  }
  else if (status >= kHttpServerErrorMin)
  {
    result.outcome = Outcome::Busy;
    result.error = kErrorHttp;
  }
  else if (status >= kHttpClientErrorMin)
  {
    result.outcome = Outcome::ConfigError;
    result.error = kErrorHttp;
  }
  else
  {
    result.outcome = Outcome::NotSent;
    result.error = kErrorHttp;
  }
  return result;
}

// A result with the given parts.
ReplyResult make_result(Outcome outcome, const char *error, std::string detail)
{
  ReplyResult result;
  result.outcome = outcome;
  result.error = error;
  result.detail = std::move(detail);
  return result;
}

// Outcome of an HTTP 200 answer of szybkisms.pl: the first message must carry an id and not be REJECTED.
ReplyResult szybkisms_accepted(const json::Value &value)
{
  const json::Value &message = value.item(0);
  const bool is_message = message.is_container();
  std::string status;
  if (is_message && truthy(message.member("status_code")))
  {
    status = js_string(message.member("status_code"));
  }
  if (status == kSzybkismsStatusRejected)
  {
    const std::string description =
        truthy(message.member("status_description")) ? clean(js_string(message.member("status_description"))) : "";
    return make_result(Outcome::NotSent, kErrorGatewayRejected, description.empty() ? status : description);
  }
  if (!is_message || !truthy(message.member("id")))
  {
    return make_result(Outcome::NotSent, kErrorBadResponse, "answer holds no accepted message");
  }
  return make_result(Outcome::Sent, "", status.empty() ? "accepted" : status);
}

// Outcome of an HTTP 200 answer of Pushover: `status` 1 is accepted.
ReplyResult pushover_accepted(const json::Value &value)
{
  if (is_one(value.member("status")))
  {
    return make_result(Outcome::Sent, "", "OK");
  }
  const std::string errors = reasons_of(value);
  return make_result(Outcome::NotSent, kErrorGatewayRejected, errors.empty() ? "status 0" : errors);
}

// Detail of an HTTP 200 `GET /account` answer: credit and currency, never the login.
CheckResult account_detail(const json::Value &value)
{
  const json::Value &credit = value.member("credit");
  if (credit.kind == json::Kind::Null)
  {
    return { false, "answer holds no credit" };
  }
  const json::Value &currency = value.member("currency");
  const std::string suffix = truthy(currency) ? " " + js_string(currency) : "";
  return { true, clean(js_string(credit) + suffix) };
}

// Detail of an HTTP 200 `users/validate.json` answer: the number of active devices, or the refusal reasons.
CheckResult validate_detail(const json::Value &value)
{
  if (is_one(value.member("status")))
  {
    const json::Value &devices = value.member("devices");
    return { true, "devices: " + std::to_string(devices.kind == json::Kind::Array ? devices.items.size() : 0) };
  }
  const std::string errors = reasons_of(value);
  return { false, errors.empty() ? "status 0" : errors };
}

// Outcome of a send reply of an HTTPS channel from its status and its parsed body (nothing: not JSON).
ReplyResult reply_of(Channel channel, int status, const std::optional<json::Value> &parsed)
{
  if (status != kHttpOk)
  {
    return failure_outcome(status, refusal_reasons(channel, parsed));
  }
  if (!parsed)
  {
    return make_result(Outcome::NotSent, kErrorBadResponse, "answer is not JSON");
  }
  return channel == Channel::Szybkisms ? szybkisms_accepted(*parsed) : pushover_accepted(*parsed);
}

// Result of a check reply of an HTTPS channel from its status and its parsed body (nothing: not JSON).
CheckResult check_of(Channel channel, int status, const std::optional<json::Value> &parsed)
{
  if (status != kHttpOk)
  {
    return CheckResult{ false, http_detail(status, refusal_reasons(channel, parsed)) };
  }
  if (!parsed)
  {
    return CheckResult{ false, "answer is not JSON" };
  }
  return channel == Channel::Szybkisms ? account_detail(*parsed) : validate_detail(*parsed);
}

// `text` with every non-overlapping `value`, left to right, replaced by `***` (split/join of JavaScript).
std::string replace_all(std::string_view text, std::string_view value)
{
  std::string out;
  std::size_t from = 0;
  for (std::size_t at = text.find(value); at != std::string_view::npos; at = text.find(value, from))
  {
    out.append(text.substr(from, at - from));
    out.append(kRedacted);
    from = at + value.size();
  }
  out.append(text.substr(from));
  return out;
}

// The parsed body with every string value redacted, keys untouched (the walk of _redactBody). A number JavaScript reads
// as infinite becomes null, as JSON.stringify writes it before Node reads the redacted body again.
json::Value redact_value(json::Value value, const std::vector<std::string> &secrets)
{
  if (value.kind == json::Kind::String)
  {
    value.text = redact(value.text, secrets);
  }
  else if (value.kind == json::Kind::Number && std::isinf(number_of(value)))
  {
    value = json::Value{};
  }
  for (json::Value &item : value.items)
  {
    item = redact_value(std::move(item), secrets);
  }
  return value;
}

// The body as Node reads it after its redaction (_redactBody): a JSON body walked, any other cleaned as text and
// parsed again; nothing (not JSON) for a body over kReplyMax, which the raw reading refused too.
std::optional<json::Value> redacted_body(const HttpReply &reply, const std::optional<json::Value> &raw,
                                         const std::vector<std::string> &secrets)
{
  if (raw)
  {
    return redact_value(*raw, secrets);
  }
  if (reply.body.size() > kReplyMax)
  {
    return std::nullopt;
  }
  return parse_reply(redact(reply.body, secrets));
}

} // namespace

// See https_channels.h.
std::optional<ReplyResult> reply_outcome(Channel channel, const HttpReply &reply)
{
  if (channel == Channel::Mqtt)
  {
    return std::nullopt;
  }
  return reply_of(channel, reply.status, parse_reply(reply.body));
}

// See https_channels.h.
std::optional<CheckResult> check_detail(Channel channel, const HttpReply &reply)
{
  if (channel == Channel::Mqtt)
  {
    return std::nullopt;
  }
  return check_of(channel, reply.status, parse_reply(reply.body));
}

// See https_channels.h.
std::string redact(std::string_view text, std::vector<std::string> secrets)
{
  std::erase(secrets, std::string());
  // Stable, as Array.prototype.sort: values of one length keep the order of the caller.
  std::stable_sort(secrets.begin(), secrets.end(),
                   [](const std::string &a, const std::string &b) { return a.size() > b.size(); });
  std::string out(text);
  for (const std::string &secret : secrets)
  {
    out = replace_all(out, secret);
  }
  return out;
}

// See https_channels.h.
std::optional<ReplyResult> reply_outcome(Channel channel, const HttpReply &reply,
                                         const std::vector<std::string> &secrets)
{
  if (channel == Channel::Mqtt)
  {
    return std::nullopt;
  }
  const std::optional<json::Value> parsed = parse_reply(reply.body);
  ReplyResult raw = reply_of(channel, reply.status, parsed);
  const ReplyResult seen = reply_of(channel, reply.status, redacted_body(reply, parsed, secrets));
  const bool same = seen.outcome == raw.outcome && std::string_view(seen.error) == raw.error;
  raw.detail = same ? seen.detail : std::string(*raw.error != '\0' ? raw.error : outcome_name(raw.outcome));
  return raw;
}

// See https_channels.h.
std::optional<CheckResult> check_detail(Channel channel, const HttpReply &reply,
                                        const std::vector<std::string> &secrets)
{
  if (channel == Channel::Mqtt)
  {
    return std::nullopt;
  }
  const std::optional<json::Value> parsed = parse_reply(reply.body);
  const CheckResult raw = check_of(channel, reply.status, parsed);
  const CheckResult seen = check_of(channel, reply.status, redacted_body(reply, parsed, secrets));
  return CheckResult{ raw.ok, seen.ok == raw.ok ? seen.detail : "HTTP " + std::to_string(reply.status) };
}

// See https_channels.h.
std::string network_detail(std::string_view text)
{
  const std::string folded = fold_spaces(text);
  return folded.substr(0, core_text::utf16_cut(folded, kDetailMax));
}

} // namespace notify::https
