// Native tests of the HTTPS transport of lib/notify/notify_https (https_transport.h, port of the Node HTTPS transport
// and its tests): one test per outcome row of the Node outcome table (attempts, `acked`, retry after 60 s, no retry
// after timeout and configuration faults), the request exactly as https_channels builds it with its limit, no number,
// token or user key in any result, retry note or check detail, the snapshot of the settings taken at the start, a port
// that stays silent, and the connection check sharing the port with an SMS; against a fake HTTPS port and fake clocks.
// Run with: pio test -e native -f native/notify/test_notify_https_transport

#include <unity.h>

#include <optional>
#include <string>
#include <vector>

#include "https_channels.h"
#include "https_settings.h"
#include "https_transport.h"
#include "notify_https_fake_port.h"

using namespace notify;
using namespace notify::https;
using test_support::http_reply;
using test_support::http_timeout;
using test_support::no_connection;

namespace
{

constexpr int64_t kStart = 1800000000000;
constexpr const char *kToken = "szybkisms-token-0123456789-abcdefghijklmnopqrstuvwxyz";
constexpr const char *kPushToken = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char *kPushUser = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr const char *kNumber = "+48600000001";
constexpr const char *kBare = "600000001";
constexpr const char *kQueued =
    R"([{"id":"m1","recipient":"+48600000001","status_code":"QUEUED","status_description":"queued","parts":1}])";

// The ref slug of the source transport and the owner pass of its owner task (the source kCheckPassMarginMs).
constexpr const char *kSlug = "clu";
constexpr uint32_t kCheckPassMarginMs = 100;
// The product name of a Pushover title.
constexpr const char *kName = "Device";

test_support::FakeHttpPort s_port;
HttpTransport s_transport{ kSlug, kCheckPassMarginMs };
int64_t s_mono = 0;

// ChannelSettings of a ready szybkisms.pl channel.
ChannelSettings szybkisms()
{
  ChannelSettings settings;
  settings.channel = Channel::Szybkisms;
  settings.szybkisms_token = kToken;
  settings.szybkisms_number = kNumber;
  return settings;
}

// ChannelSettings of a ready Pushover channel.
ChannelSettings pushover()
{
  ChannelSettings settings;
  settings.channel = Channel::Pushover;
  settings.pushover_token = kPushToken;
  settings.pushover_user = kPushUser;
  return settings;
}

// The wall time of the current fake time.
int64_t wall()
{
  return kStart + s_mono;
}

// Polls once at the current fake time.
std::optional<SendResult> poll()
{
  return s_transport.poll(s_mono, wall(), s_port);
}

// Polls twice per step (one begins a request, the next takes the fake's outcome) and moves 60 s on between steps until
// the SMS ends; at most 20 steps.
SendResult drive()
{
  for (int step = 0; step < 20; ++step)
  {
    for (int pass = 0; pass < 2; ++pass)
    {
      if (std::optional<SendResult> result = poll(); result.has_value())
      {
        return *result;
      }
    }
    s_mono += kRetryDelayMs;
  }
  TEST_FAIL_MESSAGE("the SMS did not end");
  return {};
}

// Polls until the check ends; at most 20 passes at the same time.
CheckResult check_result()
{
  for (int pass = 0; pass < 20; ++pass)
  {
    poll();
    if (std::optional<CheckResult> result = s_transport.take_check(); result.has_value())
    {
      return *result;
    }
  }
  TEST_FAIL_MESSAGE("the check did not end");
  return {};
}

// Starts an SMS with `settings` and answers every request with `outcome`.
SendResult send(const ChannelSettings &settings, const HttpOutcome &outcome, int retries = kMaxRetries)
{
  s_port.script = [outcome](std::size_t, const HttpRequest &) { return outcome; };
  s_transport.start(settings.channel, settings, kName, channel_name(settings.channel), "Awaria", retries);
  return drive();
}

// Asserts that the request equals `expected` with the limit `timeout_ms`.
void expect_request(const HttpRequest &expected, uint32_t timeout_ms, const HttpRequest &actual)
{
  TEST_ASSERT_TRUE(expected.method == actual.method);
  TEST_ASSERT_EQUAL_STRING(expected.url.c_str(), actual.url.c_str());
  TEST_ASSERT_EQUAL_size_t(expected.headers.size(), actual.headers.size());
  for (std::size_t i = 0; i < expected.headers.size(); ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected.headers[i].name.c_str(), actual.headers[i].name.c_str());
    TEST_ASSERT_EQUAL_STRING(expected.headers[i].value.c_str(), actual.headers[i].value.c_str());
  }
  TEST_ASSERT_EQUAL_STRING(expected.body.c_str(), actual.body.c_str());
  TEST_ASSERT_EQUAL_UINT32(timeout_ms, actual.timeout_ms);
}

// Asserts the one recipient entry of a result.
void expect_recipient(const SendResult &result, const char *id, const char *status, const char *hint,
                      const char *detail)
{
  TEST_ASSERT_EQUAL_size_t(1, result.recipients.size());
  TEST_ASSERT_EQUAL_STRING(id, result.recipients[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING(id, result.recipients[0].channel.c_str());
  TEST_ASSERT_EQUAL_STRING(status, result.recipients[0].status.c_str());
  TEST_ASSERT_EQUAL_STRING(hint, result.recipients[0].hint.c_str());
  TEST_ASSERT_EQUAL_STRING(detail, result.recipients[0].detail.c_str());
}

// Whether a text holds any of the secrets of the tests.
bool holds_secret(const std::string &text)
{
  for (const char *secret : { kToken, kNumber, kBare, kPushToken, kPushUser })
  {
    if (text.find(secret) != std::string::npos)
    {
      return true;
    }
  }
  return false;
}

// Everything of a result as one text.
std::string result_text(const SendResult &result)
{
  std::string text = result.ref + result.error;
  for (const AnswerRecipient &item : result.recipients)
  {
    text += item.id + item.channel + item.status + item.hint + item.detail;
  }
  return text;
}

} // namespace

// Fresh port, transport and clock.
void setUp()
{
  s_port = test_support::FakeHttpPort();
  s_transport = HttpTransport(kSlug, kCheckPassMarginMs);
  s_mono = 1000;
}

// Nothing to remove.
void tearDown()
{
}

// szybkisms.pl accepted: sent, one request with exactly the builder's fields and the 15 s limit, ref clu-<ms>-<n>.
void test_szybkisms_accepted()
{
  const ChannelSettings settings = szybkisms();
  const SendResult result = send(settings, http_reply(200, kQueued));
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  expect_request(*szybkisms_request(settings, "Awaria"), kRequestTimeoutMs, s_port.requests[0]);
  TEST_ASSERT_EQUAL_STRING(("clu-" + std::to_string(kStart + 1000) + "-1").c_str(), result.ref.c_str());
  TEST_ASSERT_TRUE(result.outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_STRING("", result.error.c_str());
  TEST_ASSERT_TRUE(result.acked);
  TEST_ASSERT_EQUAL_INT(1, result.attempts);
  TEST_ASSERT_EQUAL_INT64(kStart + 1000, *result.answered_ms);
  expect_recipient(result, "szybkisms", "sent", "", "QUEUED");
  TEST_ASSERT_EQUAL_UINT32(15000, kRequestTimeoutMs);
}

// Pushover accepted: sent, the request exactly as the builder's.
void test_pushover_accepted()
{
  const ChannelSettings settings = pushover();
  const SendResult result = send(settings, http_reply(200, R"({"status":1,"request":"r"})"));
  expect_request(pushover_request(settings, kName, "Awaria"), kRequestTimeoutMs, s_port.requests[0]);
  TEST_ASSERT_TRUE(result.outcome == Outcome::Sent);
  TEST_ASSERT_TRUE(result.acked);
  expect_recipient(result, "pushover", "sent", "", "OK");
}

// REJECTED in a 200 answer: notSent, acked, one attempt, no retry.
void test_rejected_is_not_sent_without_retry()
{
  const SendResult result =
      send(szybkisms(), http_reply(200, R"([{"status_code":"REJECTED","status_description":"no credit"}])"));
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  TEST_ASSERT_TRUE(result.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING("gatewayRejected", result.error.c_str());
  TEST_ASSERT_TRUE(result.acked);
  expect_recipient(result, "szybkisms", "failed", "gatewayRejected", "no credit");
}

// Pushover status 0 in a 200 answer: notSent without retry.
void test_pushover_status_zero_is_not_sent()
{
  const SendResult result = send(pushover(), http_reply(200, R"({"status":0,"errors":["bad"]})"));
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  TEST_ASSERT_TRUE(result.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING("bad", result.recipients[0].detail.c_str());
}

// HTTP 401, 403 and other 4xx: configError, acked, one attempt, no retry, no time spent.
void test_client_errors_are_config_errors()
{
  for (const int status : { 401, 403, 400, 404, 422 })
  {
    setUp();
    const SendResult result = send(szybkisms(), http_reply(status, R"({"title":"x"})"));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, s_port.requests.size(), std::to_string(status).c_str());
    TEST_ASSERT_TRUE(result.outcome == Outcome::ConfigError);
    TEST_ASSERT_TRUE(result.acked);
    TEST_ASSERT_EQUAL_INT(1, result.attempts);
    TEST_ASSERT_EQUAL_INT64(1000, s_mono);
  }
}

// HTTP 429 and 5xx: busy, retried after 60 s at most 3 times with a new ref each.
void test_busy_is_retried_three_times()
{
  for (const int status : { 429, 500, 503 })
  {
    setUp();
    const SendResult result = send(szybkisms(), http_reply(status, ""));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(kMaxRetries + 1, s_port.requests.size(), std::to_string(status).c_str());
    TEST_ASSERT_TRUE(result.outcome == Outcome::Busy);
    TEST_ASSERT_EQUAL_INT(4, result.attempts);
    TEST_ASSERT_TRUE(result.acked);
    TEST_ASSERT_EQUAL_STRING(("clu-" + std::to_string(kStart + 1000 + 3 * kRetryDelayMs) + "-4").c_str(),
                             result.ref.c_str());
    TEST_ASSERT_EQUAL_INT64(1000 + 3 * kRetryDelayMs, s_mono);
  }
}

// Busy then accepted: sent on the second attempt after a 60 s delay; no attempt before the delay.
void test_busy_then_accepted()
{
  s_port.script = [](std::size_t n, const HttpRequest &) {
    return n == 1 ? http_reply(503, "") : http_reply(200, kQueued);
  };
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  poll();
  TEST_ASSERT_FALSE(poll().has_value());
  s_mono += kRetryDelayMs - 1;
  poll();
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  s_mono += 1;
  poll();
  const std::optional<SendResult> result = poll();
  TEST_ASSERT_TRUE(result.has_value());
  TEST_ASSERT_EQUAL_size_t(2, s_port.requests.size());
  TEST_ASSERT_TRUE(result->outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_INT(2, result->attempts);
}

// The retries argument limits the busy retries.
void test_retries_argument_limits_retries()
{
  const SendResult result = send(szybkisms(), http_reply(503, ""), 1);
  TEST_ASSERT_EQUAL_size_t(2, s_port.requests.size());
  TEST_ASSERT_EQUAL_INT(2, result.attempts);
}

// No connection: noAck, acked false, retried after 60 s at most 3 times, the client's reason as the detail.
void test_no_connection_is_retried()
{
  const SendResult result = send(szybkisms(), no_connection("connect  failed\n(ENOTFOUND)"));
  TEST_ASSERT_EQUAL_size_t(4, s_port.requests.size());
  TEST_ASSERT_TRUE(result.outcome == Outcome::NoAck);
  TEST_ASSERT_FALSE(result.acked);
  TEST_ASSERT_EQUAL_INT(4, result.attempts);
  TEST_ASSERT_FALSE(result.answered_ms.has_value());
  TEST_ASSERT_EQUAL_STRING("noConnection", result.error.c_str());
  expect_recipient(result, "szybkisms", "failed", "noConnection", "connect failed (ENOTFOUND)");
  TEST_ASSERT_EQUAL_INT64(1000 + 3 * kRetryDelayMs, s_mono);
}

// A request the port does not start is an attempt without connection, retried.
void test_port_refusal_is_no_connection()
{
  s_port.refuse = true;
  s_transport.start(Channel::Pushover, pushover(), kName, "pushover", "x");
  const SendResult result = drive();
  TEST_ASSERT_TRUE(result.outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_INT(4, result.attempts);
  TEST_ASSERT_FALSE(result.acked);
  expect_recipient(result, "pushover", "failed", "noConnection", kDetailNotStarted);
}

// noAck then accepted: sent, acked because a request was answered.
void test_no_connection_then_accepted()
{
  s_port.script = [](std::size_t n, const HttpRequest &) {
    return n == 1 ? no_connection("fetch failed") : http_reply(200, kQueued);
  };
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  const SendResult result = drive();
  TEST_ASSERT_TRUE(result.outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_INT(2, result.attempts);
  TEST_ASSERT_TRUE(result.acked);
}

// No answer within 15 s: timeout, acked, one attempt, no retry, answered null.
void test_timeout_is_not_retried()
{
  const SendResult result = send(szybkisms(), http_timeout());
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  TEST_ASSERT_TRUE(result.outcome == Outcome::Timeout);
  TEST_ASSERT_TRUE(result.acked);
  TEST_ASSERT_EQUAL_INT(1, result.attempts);
  TEST_ASSERT_FALSE(result.answered_ms.has_value());
  expect_recipient(result, "szybkisms", "failed", "noAnswer", "timeout after 15 s");
}

// A port that stays silent: the transport counts a timeout itself kPortGraceMs past the limit, not before.
void test_silent_port_ends_as_timeout()
{
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  TEST_ASSERT_FALSE(poll().has_value());
  s_mono += kRequestTimeoutMs + kPortGraceMs - 1;
  TEST_ASSERT_FALSE(poll().has_value());
  s_mono += 1;
  const std::optional<SendResult> result = poll();
  TEST_ASSERT_TRUE(result.has_value());
  TEST_ASSERT_TRUE(result->outcome == Outcome::Timeout);
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
}

// A body with a leading byte order mark reads as fetch `.text()` reads it.
void test_byte_order_mark_is_dropped()
{
  const SendResult result = send(pushover(), http_reply(200, "\xEF\xBB\xBF{\"status\":1}"));
  TEST_ASSERT_TRUE(result.outcome == Outcome::Sent);
}

// Missing credentials, a refused number or the MQTT channel: configError without a request, acked false, attempts 0.
void test_missing_credentials_refuse_without_request()
{
  std::vector<ChannelSettings> cases(6, szybkisms());
  cases[0].szybkisms_token.clear();
  cases[1].szybkisms_number.clear();
  cases[2].szybkisms_number = "+48700000001";
  cases[3] = pushover();
  cases[3].pushover_user.clear();
  cases[4] = pushover();
  cases[4].pushover_token.clear();
  cases[5].channel = Channel::Mqtt;
  for (const ChannelSettings &settings : cases)
  {
    setUp();
    s_transport.start(settings.channel, settings, kName, "x", "x");
    const std::optional<SendResult> result = poll();
    TEST_ASSERT_TRUE(result.has_value());
    TEST_ASSERT_EQUAL_size_t(0, s_port.requests.size());
    TEST_ASSERT_TRUE(result->outcome == Outcome::ConfigError);
    TEST_ASSERT_EQUAL_STRING("recipientMissing", result->error.c_str());
    TEST_ASSERT_FALSE(result->acked);
    TEST_ASSERT_EQUAL_INT(0, result->attempts);
    TEST_ASSERT_FALSE(result->answered_ms.has_value());
    TEST_ASSERT_EQUAL_size_t(1, result->recipients.size());
    TEST_ASSERT_EQUAL_STRING("x", result->recipients[0].id.c_str());
    TEST_ASSERT_EQUAL_STRING(channel_name(settings.channel), result->recipients[0].channel.c_str());
    TEST_ASSERT_EQUAL_STRING("failed", result->recipients[0].status.c_str());
    TEST_ASSERT_EQUAL_STRING("recipientMissing", result->recipients[0].hint.c_str());
    TEST_ASSERT_EQUAL_STRING(settings.channel == Channel::Mqtt ? "no HTTPS channel" : "credentials missing",
                             result->recipients[0].detail.c_str());
    TEST_ASSERT_EQUAL_STRING(("clu-" + std::to_string(kStart + 1000) + "-1").c_str(), result->ref.c_str());
  }
}

// Refs stay unique within one millisecond.
void test_refs_stay_unique()
{
  const std::string first = send(szybkisms(), http_reply(200, kQueued)).ref;
  const std::string second = send(szybkisms(), http_reply(200, kQueued)).ref;
  TEST_ASSERT_EQUAL_STRING(("clu-" + std::to_string(kStart + 1000) + "-1").c_str(), first.c_str());
  TEST_ASSERT_EQUAL_STRING(("clu-" + std::to_string(kStart + 1000) + "-2").c_str(), second.c_str());
}

// Secrets and the number never appear in a result or a retry note, even when the gateway or the client echoes them.
void test_secrets_never_appear()
{
  const std::string echo = std::string(kToken) + " " + kNumber + " " + kBare + " " + kPushToken;
  ChannelSettings settings = szybkisms();
  settings.pushover_token = kPushToken;
  settings.pushover_user = kPushUser;
  const std::vector<HttpOutcome> outcomes = {
    http_reply(200, R"([{"status_code":"REJECTED","status_description":"bad )" + echo + R"( end"}])"),
    http_reply(400, R"({"title":")" + echo + R"("})"),
    no_connection("fetch failed " + echo + " " + kPushUser),
  };
  for (const HttpOutcome &outcome : outcomes)
  {
    setUp();
    const SendResult result = send(settings, outcome, 0);
    TEST_ASSERT_FALSE_MESSAGE(holds_secret(result_text(result)), result_text(result).c_str());
  }
  setUp();
  s_port.script = [&outcomes](std::size_t, const HttpRequest &) { return outcomes[2]; };
  s_transport.start(Channel::Szybkisms, settings, kName, "szybkisms", "x");
  poll();
  poll();
  const std::optional<Transport::RetryNote> note = s_transport.take_retry();
  TEST_ASSERT_TRUE(note.has_value());
  TEST_ASSERT_TRUE(note->outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_STRING("fetch failed *** *** *** *** ***", note->detail.c_str());
  TEST_ASSERT_FALSE(s_transport.take_retry().has_value());
  setUp();
  const SendResult rejected = send(settings, outcomes[0]);
  TEST_ASSERT_EQUAL_STRING("bad *** *** *** *** end", rejected.recipients[0].detail.c_str());
}

// A short secret is replaced too, whatever its length.
void test_short_secret_is_replaced()
{
  ChannelSettings settings = szybkisms();
  settings.szybkisms_token = "Zq9";
  const SendResult result =
      send(settings, http_reply(200, R"([{"status_code":"REJECTED","status_description":"token Zq9 refused"}])"));
  TEST_ASSERT_EQUAL_STRING("token *** refused", result.recipients[0].detail.c_str());
}

// A 1-character token cannot turn REJECTED into sent: the outcome is decided on the raw body.
void test_one_character_token_cannot_change_the_outcome()
{
  ChannelSettings settings = szybkisms();
  settings.szybkisms_token = "E";
  const SendResult result = send(
      settings, http_reply(200, R"([{"id":"m1","status_code":"REJECTED","status_description":"bad E end"}])"));
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  TEST_ASSERT_TRUE(result.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING("gatewayRejected", result.error.c_str());
  TEST_ASSERT_EQUAL_STRING("failed", result.recipients[0].status.c_str());
  TEST_ASSERT_EQUAL(std::string::npos, result.recipients[0].detail.find('E'));
}

// The retried attempt redacts the token and number of the send in flight after the settings changed.
void test_snapshot_of_the_settings_is_redacted()
{
  ChannelSettings settings = szybkisms();
  s_port.script = [](std::size_t n, const HttpRequest &) {
    return n == 1 ? http_reply(503, "")
                  : http_reply(200, std::string(R"([{"status_code":"REJECTED","status_description":"bad )") +
                                        kToken + " " + kNumber + R"( end"}])");
  };
  s_transport.start(Channel::Szybkisms, settings, kName, "szybkisms", "x");
  settings.szybkisms_token = "other-token";
  settings.szybkisms_number.clear();
  const SendResult result = drive();
  TEST_ASSERT_EQUAL_INT(2, result.attempts);
  TEST_ASSERT_EQUAL_STRING("bad *** *** end", result.recipients[0].detail.c_str());
  TEST_ASSERT_EQUAL_STRING(s_port.requests[0].body.c_str(), s_port.requests[1].body.c_str());
}

// The secrets of the redaction: the stored ones, the form's, the number as +48…, its 9 digits and the stored text.
void test_secrets_of_settings_and_form()
{
  ChannelSettings settings = szybkisms();
  settings.pushover_user = kPushUser;
  const std::vector<std::string> stored = secrets_of(settings);
  const std::vector<std::string> expected = { kToken, kPushUser, kNumber, kBare, kNumber };
  TEST_ASSERT_EQUAL_size_t(expected.size(), stored.size());
  for (std::size_t i = 0; i < expected.size(); ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected[i].c_str(), stored[i].c_str());
  }
  CheckFields fields;
  fields.szybkisms_token = "form-token";
  settings.szybkisms_number = "+48700000001";
  const std::vector<std::string> form = secrets_of(settings, &fields);
  const std::vector<std::string> expected_form = { kToken, "form-token", kPushUser, "+48700000001" };
  TEST_ASSERT_EQUAL_size_t(expected_form.size(), form.size());
  for (std::size_t i = 0; i < expected_form.size(); ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected_form[i].c_str(), form[i].c_str());
  }
}

// Check szybkisms.pl: GET /account with the given token and the 8 s limit, ok with the credit.
void test_check_szybkisms()
{
  s_port.script = [](std::size_t, const HttpRequest &) {
    return http_reply(200, R"({"login":"me","credit":12.5,"currency":"PLN"})");
  };
  CheckFields fields;
  fields.szybkisms_token = "form-token";
  fields.szybkisms_sandbox = true;
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  const CheckResult result = check_result();
  expect_request(*check_request(Channel::Szybkisms, fields), kCheckTimeoutMs - kCheckPassMarginMs, s_port.requests[0]);
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_EQUAL_STRING("12.5 PLN", result.detail.c_str());
  TEST_ASSERT_EQUAL_UINT32(8000, kCheckTimeoutMs);
  TEST_ASSERT_FALSE(s_transport.take_check().has_value());
}

// Check Pushover: POST validate.json with the given fields.
void test_check_pushover()
{
  s_port.script = [](std::size_t, const HttpRequest &) { return http_reply(200, R"({"status":1,"devices":["a"]})"); };
  CheckFields fields;
  fields.pushover_token = kPushToken;
  fields.pushover_user = kPushUser;
  s_transport.start_check(Channel::Pushover, fields, pushover(), s_mono);
  const CheckResult result = check_result();
  TEST_ASSERT_EQUAL_STRING(check_request(Channel::Pushover, fields)->body.c_str(), s_port.requests[0].body.c_str());
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_EQUAL_STRING("devices: 1", result.detail.c_str());
}

// Check with a refused token: ok false with the HTTP reason.
void test_check_refused()
{
  s_port.script = [](std::size_t, const HttpRequest &) { return http_reply(401, ""); };
  CheckFields fields;
  fields.szybkisms_token = "x";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  const CheckResult result = check_result();
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("HTTP 401", result.detail.c_str());
}

// Check without credentials or for the MQTT channel: ok false at the next poll, without a request.
void test_check_without_credentials()
{
  s_transport.start_check(Channel::Szybkisms, CheckFields{}, szybkisms(), s_mono);
  CheckResult result = check_result();
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("token missing", result.detail.c_str());
  CheckFields token_only;
  token_only.pushover_token = kPushToken;
  s_transport.start_check(Channel::Pushover, token_only, pushover(), s_mono);
  result = check_result();
  TEST_ASSERT_EQUAL_STRING("token or user key missing", result.detail.c_str());
  s_transport.start_check(Channel::Mqtt, CheckFields{}, szybkisms(), s_mono);
  result = check_result();
  TEST_ASSERT_EQUAL_STRING("no HTTPS channel", result.detail.c_str());
  TEST_ASSERT_EQUAL_size_t(0, s_port.requests.size());
}

// Check without an answer: ok false with the timeout reason of the 8 s limit; a silent port ends it at limit + grace.
void test_check_timeout()
{
  s_port.script = [](std::size_t, const HttpRequest &) { return http_timeout(); };
  CheckFields fields;
  fields.szybkisms_token = "x";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  CheckResult result = check_result();
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("timeout after 8 s", result.detail.c_str());
}

// An idle port and a gateway that never answers: the request gets the time left minus one pass, and the check ends
// with Node's timeout detail 8 s after it started, not later.
void test_check_ends_by_8_s_on_a_silent_gateway()
{
  CheckFields fields;
  fields.szybkisms_token = "x";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  s_mono += 40;
  poll();
  TEST_ASSERT_EQUAL_UINT32(kCheckTimeoutMs - 40 - kCheckPassMarginMs, s_port.requests[0].timeout_ms);
  s_mono = 1000 + kCheckTimeoutMs - 1;
  poll();
  TEST_ASSERT_FALSE(s_transport.take_check().has_value());
  s_mono += 1;
  poll();
  const CheckResult result = *s_transport.take_check();
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("timeout after 8 s", result.detail.c_str());
}

// A check that waits behind an SMS request in flight ends 8 s after it started with Node's timeout detail, without a
// request of its own; the SMS goes on.
void test_check_behind_an_sms_ends_at_8_s()
{
  s_port.hold = true;
  s_port.script = [](std::size_t, const HttpRequest &) { return http_reply(200, kQueued); };
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  poll();
  CheckFields fields;
  fields.szybkisms_token = "tok-9";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  s_mono += kCheckTimeoutMs - 1;
  poll();
  TEST_ASSERT_FALSE(s_transport.take_check().has_value());
  s_mono += 1;
  poll();
  const CheckResult result = *s_transport.take_check();
  TEST_ASSERT_EQUAL_STRING("timeout after 8 s", result.detail.c_str());
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  s_port.hold = false;
  const std::optional<SendResult> sent = poll();
  TEST_ASSERT_TRUE(sent.has_value() && sent->outcome == Outcome::Sent);
  poll();
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
}

// Too little time left when the port frees: the check ends without a request.
void test_check_without_time_left_makes_no_request()
{
  s_port.hold = true;
  s_port.script = [](std::size_t, const HttpRequest &) { return http_reply(200, kQueued); };
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  poll();
  CheckFields fields;
  fields.szybkisms_token = "tok-9";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  s_mono += kCheckTimeoutMs - kCheckPassMarginMs;
  s_port.hold = false;
  poll();
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  const CheckResult result = *s_transport.take_check();
  TEST_ASSERT_EQUAL_STRING("timeout after 8 s", result.detail.c_str());
}

// Check without a connection: ok false, no retry, the secrets of the form and of the settings redacted.
void test_check_no_connection_is_redacted()
{
  s_port.script = [](std::size_t, const HttpRequest &) {
    return no_connection(std::string("fetch failed form-token ") + kToken + " " + kNumber);
  };
  CheckFields fields;
  fields.szybkisms_token = "form-token";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  const CheckResult result = check_result();
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("fetch failed *** *** ***", result.detail.c_str());
}

// A check redacts the form token and the number echoed by the gateway.
void test_check_redacts_an_echo()
{
  s_port.script = [](std::size_t, const HttpRequest &) {
    return http_reply(200, std::string(R"({"status":0,"errors":["form-token )") + kNumber + R"("]})");
  };
  CheckFields fields;
  fields.pushover_token = "form-token";
  fields.pushover_user = kPushUser;
  s_transport.start_check(Channel::Pushover, fields, szybkisms(), s_mono);
  const CheckResult result = check_result();
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING("*** ***", result.detail.c_str());
}

// A check waits for the request of an SMS in flight and an SMS waits for a check: one request in the port at a time.
void test_check_and_sms_share_the_port()
{
  s_port.script = [](std::size_t n, const HttpRequest &) {
    return n == 1 ? http_reply(200, kQueued) : http_reply(200, R"({"credit":1,"currency":"PLN"})");
  };
  s_port.hold = true;
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  poll();
  CheckFields fields;
  fields.szybkisms_token = "t";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  poll();
  TEST_ASSERT_EQUAL_size_t(1, s_port.requests.size());
  s_port.hold = false;
  TEST_ASSERT_TRUE(poll().has_value());
  TEST_ASSERT_EQUAL_size_t(2, s_port.requests.size());
  TEST_ASSERT_EQUAL_STRING("1 PLN", check_result().detail.c_str());
  s_port.hold = true;
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  poll();
  s_transport.start(Channel::Szybkisms, szybkisms(), kName, "szybkisms", "x");
  poll();
  TEST_ASSERT_EQUAL_size_t(3, s_port.requests.size());
  TEST_ASSERT_EQUAL_STRING(s_port.requests[1].url.c_str(), s_port.requests[2].url.c_str());
}

// A new check replaces one that has not ended: the outcome of the old request is dropped, the new one begins after it.
void test_new_check_replaces_the_old()
{
  s_port.script = [](std::size_t n, const HttpRequest &) {
    return n == 1 ? http_reply(401, "") : http_reply(200, R"({"credit":2,"currency":"PLN"})");
  };
  s_port.hold = true;
  CheckFields fields;
  fields.szybkisms_token = "t";
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  poll();
  s_transport.start_check(Channel::Szybkisms, fields, szybkisms(), s_mono);
  s_port.hold = false;
  const CheckResult result = check_result();
  TEST_ASSERT_EQUAL_size_t(2, s_port.requests.size());
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_EQUAL_STRING("2 PLN", result.detail.c_str());
}

// The timeout detail names the whole limit in seconds, as Node's `timeout after ${limitMs / 1000} s`: the answer of
// POST /api/sms/check when the service did not end the check in time.
void test_timeout_detail_names_the_limit()
{
  TEST_ASSERT_EQUAL_STRING("timeout after 8 s", timeout_detail(kCheckTimeoutMs).c_str());
  TEST_ASSERT_EQUAL_STRING("timeout after 15 s", timeout_detail(kRequestTimeoutMs).c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_szybkisms_accepted);
  RUN_TEST(test_pushover_accepted);
  RUN_TEST(test_rejected_is_not_sent_without_retry);
  RUN_TEST(test_pushover_status_zero_is_not_sent);
  RUN_TEST(test_client_errors_are_config_errors);
  RUN_TEST(test_busy_is_retried_three_times);
  RUN_TEST(test_busy_then_accepted);
  RUN_TEST(test_retries_argument_limits_retries);
  RUN_TEST(test_no_connection_is_retried);
  RUN_TEST(test_port_refusal_is_no_connection);
  RUN_TEST(test_no_connection_then_accepted);
  RUN_TEST(test_timeout_is_not_retried);
  RUN_TEST(test_silent_port_ends_as_timeout);
  RUN_TEST(test_byte_order_mark_is_dropped);
  RUN_TEST(test_missing_credentials_refuse_without_request);
  RUN_TEST(test_refs_stay_unique);
  RUN_TEST(test_secrets_never_appear);
  RUN_TEST(test_short_secret_is_replaced);
  RUN_TEST(test_one_character_token_cannot_change_the_outcome);
  RUN_TEST(test_snapshot_of_the_settings_is_redacted);
  RUN_TEST(test_secrets_of_settings_and_form);
  RUN_TEST(test_check_szybkisms);
  RUN_TEST(test_check_pushover);
  RUN_TEST(test_check_refused);
  RUN_TEST(test_check_without_credentials);
  RUN_TEST(test_check_timeout);
  RUN_TEST(test_check_ends_by_8_s_on_a_silent_gateway);
  RUN_TEST(test_check_behind_an_sms_ends_at_8_s);
  RUN_TEST(test_check_without_time_left_makes_no_request);
  RUN_TEST(test_check_no_connection_is_redacted);
  RUN_TEST(test_check_redacts_an_echo);
  RUN_TEST(test_check_and_sms_share_the_port);
  RUN_TEST(test_new_check_replaces_the_old);
  RUN_TEST(test_timeout_detail_names_the_limit);
  return UNITY_END();
}
