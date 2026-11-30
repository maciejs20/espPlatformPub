// Native tests of lib/notify/notify_https (https_channels, https_json) against the Node vectors of the HTTPS
// notification channels: the requests of szybkisms.pl and Pushover (method, URL, header list and body bytes, with JSON
// escaping), the requests of the connection check, the mapping of every reply row of the Node outcome table to an
// outcome, error and detail (phone numbers and keys redacted, white space folded, cut to 200 UTF-16 units), the check
// details and the readiness of a channel. Vectors: test/native/fixtures/notify_https_vectors.h.
// Run with: pio test -e native -f native/notify/test_notify_https_channels

#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "https_channels.h"
#include "https_json.h"
#include "https_settings.h"
#include "json_escape_cases.h"
#include "notify_https_test_util.h"
#include "notify_https_vectors.h"
#include "notify_transport.h"

using namespace notify;
using namespace notify::https;

namespace
{

// The vector helpers of the HTTPS channel suites (fixtures/notify_https_test_util.h).
using test_support::channel_settings_of;
using test_support::expect_same;
using test_support::name_of_settings;
using test_support::parse;

// The channel of a vector name.
Channel channel_of(const char *name)
{
  Channel channel = Channel::Mqtt;
  TEST_ASSERT_TRUE_MESSAGE(parse_channel(name, channel, test_support::kVectorKeys.old_mqtt_name), name);
  return channel;
}

// A request in the shape of the vector: {method, url, headers as [name, value] pairs, body}.
void request_to_json(const HttpRequest &request, JsonObject out)
{
  out["method"] = request.method == HttpMethod::Get ? "GET" : "POST";
  out["url"] = request.url;
  JsonArray headers = out["headers"].to<JsonArray>();
  for (const Header &header : request.headers)
  {
    JsonArray pair = headers.add<JsonArray>();
    pair.add(header.name);
    pair.add(header.value);
  }
  out["body"] = request.body;
}

// Name of a request case: channel and text.
std::string name_of(JsonObjectConst item)
{
  return std::string(item["channel"].as<const char *>()) + " " + item["text"].as<const char *>();
}

// A request of the vector (or its absence) in the vector's shape, null when there is none.
void expect_request(const std::optional<HttpRequest> &request, JsonVariantConst expected, const std::string &name)
{
  JsonDocument actual;
  if (request)
  {
    request_to_json(*request, actual.to<JsonObject>());
  }
  expect_same(actual.as<JsonVariantConst>(), expected, name);
}

// Every send request of szybkisms.pl equals Node's: method, URL (sandbox), headers, body bytes, or no request.
void test_szybkisms_requests_match_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kRequests);
  int built = 0;
  int refused = 0;
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    if (std::string(item["channel"].as<const char *>()) != "szybkisms")
    {
      continue;
    }
    const std::string name = name_of(item);
    const ChannelSettings settings = channel_settings_of(item["settings"]);
    const std::optional<HttpRequest> request = szybkisms_request(settings, item["text"].as<const char *>());
    expect_request(request, item["output"], name);
    if (request)
    {
      ++built;
    }
    else
    {
      ++refused;
    }
  }
  TEST_ASSERT_EQUAL(16, built);
  TEST_ASSERT_EQUAL(4, refused);
}

// Every send request of Pushover equals Node's: URL, headers, body bytes with the bridge name as the title.
void test_pushover_requests_match_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kRequests);
  int checked = 0;
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    if (std::string(item["channel"].as<const char *>()) != "pushover")
    {
      continue;
    }
    const ChannelSettings settings = channel_settings_of(item["settings"]);
    JsonDocument actual;
    const HttpRequest request =
        pushover_request(settings, name_of_settings(item["settings"]), item["text"].as<const char *>());
    request_to_json(request, actual.to<JsonObject>());
    expect_same(actual.as<JsonVariantConst>(), item["output"], name_of(item));
    ++checked;
  }
  TEST_ASSERT_EQUAL(12, checked);
}

// Every connection check request equals Node's for both channels, sandbox on and off; the MQTT channel has none.
void test_check_requests_match_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kCheckRequests);
  TEST_ASSERT_EQUAL(6, cases.size());
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    const JsonObjectConst fields = item["fields"];
    CheckFields check;
    check.szybkisms_token = fields["smsSzybkismsToken"].as<const char *>();
    check.szybkisms_sandbox = fields["smsSzybkismsSandbox"].as<bool>();
    check.pushover_token = fields["smsPushoverToken"].as<const char *>();
    check.pushover_user = fields["smsPushoverUser"].as<const char *>();
    const std::string name =
        std::string(item["channel"].as<const char *>()) + " " + fields["smsSzybkismsToken"].as<const char *>();
    expect_request(check_request(channel_of(item["channel"].as<const char *>()), check), item["output"], name);
  }
}

// The name of a reply case.
std::string reply_name(JsonObjectConst item)
{
  return std::string(item["channel"].as<const char *>()) + " " + std::to_string(item["status"].as<int>()) + " "
         + item["body"].as<const char *>();
}

// Every reply of a send request maps to Node's outcome, error code and detail (status and body rows of §5.3).
void test_send_replies_match_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kReplies);
  int checked = 0;
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    if (!item["send"].as<bool>())
    {
      continue; // a connection check body: no send case
    }
    const HttpReply reply{ item["status"].as<int>(), item["body"].as<const char *>() };
    const std::optional<ReplyResult> result = reply_outcome(channel_of(item["channel"].as<const char *>()), reply);
    JsonDocument actual;
    if (result)
    {
      actual["outcome"] = outcome_name(result->outcome);
      actual["error"] = result->error;
      actual["detail"] = result->detail;
    }
    expect_same(actual.as<JsonVariantConst>(), item["outcome"], reply_name(item));
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 200);
}

// Every reply of a connection check maps to Node's ok flag and detail (credit and currency, device count, reasons).
void test_check_details_match_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kReplies);
  int checked = 0;
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    const HttpReply reply{ item["status"].as<int>(), item["body"].as<const char *>() };
    const std::optional<CheckResult> result = check_detail(channel_of(item["channel"].as<const char *>()), reply);
    JsonDocument actual;
    if (result)
    {
      actual["ok"] = result->ok;
      actual["detail"] = result->detail;
    }
    expect_same(actual.as<JsonVariantConst>(), item["check"], reply_name(item));
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 250);
}

// Readiness equals Node's for every channel with its credentials present, missing or refused.
void test_channel_ready_matches_node()
{
  const JsonDocument cases = parse(notify_https_vectors::kReady);
  TEST_ASSERT_EQUAL(15, cases.size());
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    const ChannelSettings settings = channel_settings_of(item["settings"]);
    TEST_ASSERT_EQUAL_MESSAGE(item["ready"].as<bool>() ? 1 : 0, channel_ready(settings) ? 1 : 0,
                              item["settings"]["smsChannel"].as<const char *>());
  }
}

// The MQTT channel has no HTTPS request: the builders and readers return nothing instead of Node's UsageError.
void test_mqtt_channel_has_no_https_request()
{
  TEST_ASSERT_FALSE(check_request(Channel::Mqtt, CheckFields{}).has_value());
  TEST_ASSERT_FALSE(reply_outcome(Channel::Mqtt, HttpReply{ 200, "{}" }).has_value());
  TEST_ASSERT_FALSE(check_detail(Channel::Mqtt, HttpReply{ 200, "{}" }).has_value());
}

// `levels` nested empty arrays.
std::string nested_arrays(int levels)
{
  return std::string(static_cast<std::size_t>(levels), '[') + std::string(static_cast<std::size_t>(levels), ']');
}

// `levels` nested objects around the number 1.
std::string nested_objects(int levels)
{
  std::string text;
  for (int i = 0; i < levels; ++i)
  {
    text += "{\"a\":";
  }
  return text + "1" + std::string(static_cast<std::size_t>(levels), '}');
}

// Nesting of 32 arrays reads, 33 is refused (the bound of the device stack; Node reads any depth).
void test_json_nesting_is_bounded()
{
  TEST_ASSERT_TRUE(json::parse(nested_arrays(json::kMaxDepth)).has_value());
  TEST_ASSERT_FALSE(json::parse(nested_arrays(json::kMaxDepth + 1)).has_value());
  TEST_ASSERT_TRUE(json::parse(nested_objects(json::kMaxDepth)).has_value());
  TEST_ASSERT_FALSE(json::parse(nested_objects(json::kMaxDepth + 1)).has_value());
}

// A lone surrogate escape reads as U+FFFD (Node keeps the lone surrogate, which has no UTF-8 form).
void test_json_lone_surrogate_reads_as_replacement()
{
  const std::optional<json::Value> high = json::parse("[\"\\ud83d\"]");
  TEST_ASSERT_TRUE(high.has_value());
  TEST_ASSERT_EQUAL_STRING("\xEF\xBF\xBD", high->item(0).text.c_str());
  const std::optional<json::Value> low = json::parse("[\"\\ude00x\"]");
  TEST_ASSERT_TRUE(low.has_value());
  TEST_ASSERT_EQUAL_STRING("\xEF\xBF\xBDx", low->item(0).text.c_str());
}

// A Pushover refusal body whose only reason is `reason` (JSON text, escapes allowed).
std::string refusal_body(const std::string &reason)
{
  return "{\"status\":0,\"errors\":[\"" + reason + "\"]}";
}

// The detail of a Pushover 200 refusal with that reason.
std::string refusal_detail(const std::string &reason)
{
  const std::optional<ReplyResult> result =
      reply_outcome(Channel::Pushover, HttpReply{ 200, refusal_body(reason) });
  TEST_ASSERT_TRUE(result.has_value());
  return result->detail;
}

// A body longer than kReplyMax is not read: the outcome of a 200 answer that is not JSON, the check says so, a refusal
// reason is not read; exactly kReplyMax bytes are read.
void test_reply_body_is_bounded()
{
  const std::string ok_body = "{\"status\":1}";
  const std::string at_limit = ok_body + std::string(kReplyMax - ok_body.size(), ' ');
  const std::string over_limit = at_limit + " ";
  TEST_ASSERT_EQUAL(kReplyMax, at_limit.size());
  TEST_ASSERT_TRUE(reply_outcome(Channel::Pushover, HttpReply{ 200, at_limit })->outcome == Outcome::Sent);
  const ReplyResult over = *reply_outcome(Channel::Pushover, HttpReply{ 200, over_limit });
  TEST_ASSERT_TRUE(over.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING(kErrorBadResponse, over.error);
  TEST_ASSERT_EQUAL_STRING("answer is not JSON", over.detail.c_str());
  TEST_ASSERT_TRUE(check_detail(Channel::Pushover, HttpReply{ 200, at_limit })->ok);
  const CheckResult check = *check_detail(Channel::Pushover, HttpReply{ 200, over_limit });
  TEST_ASSERT_FALSE(check.ok);
  TEST_ASSERT_EQUAL_STRING("answer is not JSON", check.detail.c_str());
  const std::string reasons = refusal_body("x") + std::string(kReplyMax, ' ');
  TEST_ASSERT_EQUAL_STRING("HTTP 400", reply_outcome(Channel::Pushover, HttpReply{ 400, reasons })->detail.c_str());
}

// A text of kMaxValues values reads, one more is refused (a hostile body must not allocate without bound).
void test_json_value_count_is_bounded()
{
  const auto numbers = [](std::size_t count) {
    std::string text = "[";
    for (std::size_t i = 0; i < count; ++i)
    {
      text += i == 0 ? "0" : ",0";
    }
    return text + "]";
  };
  TEST_ASSERT_TRUE(json::parse(numbers(json::kMaxValues - 1)).has_value());
  TEST_ASSERT_FALSE(json::parse(numbers(json::kMaxValues)).has_value());
}

// A reason cut inside a surrogate pair by the 200-unit limit ends in U+FFFD (Node's lone surrogate as a page shows
// it); a pair that fits whole, or a cut before it, does not. Compared against explicit bytes, not the fixture.
void test_detail_cut_inside_a_pair_ends_in_replacement()
{
  const std::string emoji = "\xF0\x9F\x98\x80";
  TEST_ASSERT_EQUAL_STRING((std::string(199, 'a') + "\xEF\xBF\xBD").c_str(),
                           refusal_detail(std::string(199, 'a') + emoji).c_str());
  TEST_ASSERT_EQUAL_STRING((std::string(198, 'a') + emoji).c_str(),
                           refusal_detail(std::string(198, 'a') + emoji + "b").c_str());
  TEST_ASSERT_EQUAL_STRING((std::string(199, 'a') + "b").c_str(),
                           refusal_detail(std::string(199, 'a') + "b" + emoji).c_str());
}

// Invalid UTF-8 in a reply is replaced by U+FFFD before parsing, one per maximal invalid part, as the decoder of
// Node's fetch `.text()` does (expected counts taken from Node's Buffer.toString).
void test_invalid_utf8_reply_is_decoded_with_replacement()
{
  const std::string bad = "\xEF\xBF\xBD";
  TEST_ASSERT_EQUAL_STRING(bad.c_str(), refusal_detail("\xFF").c_str());
  TEST_ASSERT_EQUAL_STRING(bad.c_str(), refusal_detail("\xE2\x82").c_str());
  TEST_ASSERT_EQUAL_STRING((bad + bad + bad).c_str(), refusal_detail("\xED\xA0\x80").c_str());
  TEST_ASSERT_EQUAL_STRING(bad.c_str(), refusal_detail("\xF0\x9F\x98").c_str());
  TEST_ASSERT_EQUAL_STRING(("A" + bad + bad + "B").c_str(), refusal_detail("A\xC0\x80" "B").c_str());
  TEST_ASSERT_EQUAL_STRING((bad + bad + bad + bad).c_str(), refusal_detail("\xF4\x90\x80\x80").c_str());
  TEST_ASSERT_EQUAL_STRING((bad + bad + bad).c_str(), refusal_detail("\xE0\x80\x80").c_str());
  const std::string valid = "\xC3\xB3 \xE2\x82\xAC \xF0\x9F\x98\x80";
  TEST_ASSERT_EQUAL_STRING(valid.c_str(), refusal_detail(valid).c_str());
}

// The codes of the reply mapping and of the transport are the strings both versions share (sms-channels.md §5.3).
void test_error_codes_are_the_shared_strings()
{
  TEST_ASSERT_EQUAL_STRING("gatewayRejected", kErrorGatewayRejected);
  TEST_ASSERT_EQUAL_STRING("unauthorized", kErrorUnauthorized);
  TEST_ASSERT_EQUAL_STRING("http", kErrorHttp);
  TEST_ASSERT_EQUAL_STRING("badResponse", kErrorBadResponse);
  TEST_ASSERT_EQUAL_STRING("rateLimited", kErrorRateLimited);
  TEST_ASSERT_EQUAL_STRING("noConnection", kErrorNoConnection);
  TEST_ASSERT_EQUAL_STRING("noAnswer", kErrorNoAnswer);
  TEST_ASSERT_EQUAL_STRING("recipientMissing", kErrorRecipientMissing);
}

// Every secret is replaced by `***` one after another, longest first, whatever its length; empty ones are skipped
// (expected value from Node's `_redact`).
void test_redact_replaces_longest_first()
{
  TEST_ASSERT_EQUAL_STRING("a*********b***", redact("a**b*", { "*", "", "**" }).c_str());
  TEST_ASSERT_EQUAL_STRING("x *** y ***", redact("x Zq9c y Zq9", { "Zq9", "Zq9c" }).c_str());
  TEST_ASSERT_EQUAL_STRING("plain", redact("plain", {}).c_str());
}

// A send reply is decided on the raw body and its detail comes from the body with the secrets replaced in its string
// values (never its keys); when the replacement changes the decision the error code stands in (_mapReply, expected
// values from Node).
void test_redacted_reply_decides_on_the_raw_body()
{
  const std::vector<std::string> one = { "E" };
  const ReplyResult rejected = *reply_outcome(
      Channel::Szybkisms,
      HttpReply{ 200, R"([{"id":"m1","status_code":"REJECTED","status_description":"bad E end"}])" }, one);
  TEST_ASSERT_TRUE(rejected.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING(kErrorGatewayRejected, rejected.error);
  TEST_ASSERT_EQUAL_STRING("gatewayRejected", rejected.detail.c_str());
  const ReplyResult queued = *reply_outcome(
      Channel::Szybkisms, HttpReply{ 200, R"([{"id":"m1","status_code":"QUEUED","status_description":"q"}])" }, one);
  TEST_ASSERT_TRUE(queued.outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_STRING("QU***U***D", queued.detail.c_str());
  const ReplyResult refused = *reply_outcome(
      Channel::Pushover, HttpReply{ 400, R"({"status":0,"errors":["user E invalid 600 000 001"]})" }, one);
  TEST_ASSERT_TRUE(refused.outcome == Outcome::ConfigError);
  TEST_ASSERT_EQUAL_STRING("HTTP 400: user *** invalid ***", refused.detail.c_str());
  const ReplyResult text = *reply_outcome(Channel::Pushover, HttpReply{ 200, "x E" }, one);
  TEST_ASSERT_TRUE(text.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING("answer is not JSON", text.detail.c_str());
  TEST_ASSERT_FALSE(reply_outcome(Channel::Mqtt, HttpReply{ 200, "{}" }, one).has_value());
}

// A secret with a quote and a backslash is found in the decoded string of a JSON body.
void test_redacted_reply_finds_an_escaped_secret()
{
  const ReplyResult result = *reply_outcome(
      Channel::Szybkisms,
      HttpReply{ 200, R"([{"status_code":"REJECTED","status_description":"token ab\"cd\\ef refused"}])" },
      { "ab\"cd\\ef" });
  TEST_ASSERT_EQUAL_STRING("token *** refused", result.detail.c_str());
}

// A body that is not JSON is cleaned as text before it is read again (here the cleaning makes it JSON, so the error
// code stands in; expected value from Node); a body over kReplyMax stays unread.
void test_redacted_text_body_is_cleaned()
{
  const ReplyResult text = *reply_outcome(Channel::Pushover, HttpReply{ 200, "[\"a\"b\"]" }, { "\"b" });
  TEST_ASSERT_TRUE(text.outcome == Outcome::NotSent);
  TEST_ASSERT_EQUAL_STRING(kErrorBadResponse, text.error);
  TEST_ASSERT_EQUAL_STRING("badResponse", text.detail.c_str());
  const std::string over = "{\"status\":1}" + std::string(kReplyMax, 'Q');
  const ReplyResult long_body =
      *reply_outcome(Channel::Pushover, HttpReply{ 200, over }, { std::string(kReplyMax, 'Q') });
  TEST_ASSERT_EQUAL_STRING("answer is not JSON", long_body.detail.c_str());
}

// A check is decided on the raw body; when the replacement changes `ok`, `HTTP <status>` stands in (an infinite
// credit reads as null after Node's JSON round trip, expected values from Node's `_checkReply`).
void test_redacted_check_decides_on_the_raw_body()
{
  const CheckResult infinite =
      *check_detail(Channel::Szybkisms, HttpReply{ 200, R"({"credit":1e400,"currency":"PLN"})" }, { "E" });
  TEST_ASSERT_TRUE(infinite.ok);
  TEST_ASSERT_EQUAL_STRING("HTTP 200", infinite.detail.c_str());
  const CheckResult credit = *check_detail(Channel::Szybkisms, HttpReply{ 200, R"({"credit":1,"currency":"PLN"})" },
                                           { "c" });
  TEST_ASSERT_TRUE(credit.ok);
  TEST_ASSERT_EQUAL_STRING("1 PLN", credit.detail.c_str());
  const CheckResult refused =
      *check_detail(Channel::Szybkisms, HttpReply{ 401, R"({"title":"Unauthorized: form-token +48600000001"})" },
                    { "form-token", "+48600000001" });
  TEST_ASSERT_FALSE(refused.ok);
  TEST_ASSERT_EQUAL_STRING("HTTP 401", refused.detail.c_str());
  TEST_ASSERT_FALSE(check_detail(Channel::Mqtt, HttpReply{ 200, "{}" }, {}).has_value());
}

// A network error text is one line of at most kDetailMax UTF-16 units (errorText of http-transport.js).
void test_network_detail_folds_and_cuts()
{
  TEST_ASSERT_EQUAL_STRING("connect failed (ECONNREFUSED)",
                           network_detail("  connect\n failed\t (ECONNREFUSED) ").c_str());
  TEST_ASSERT_EQUAL_STRING(std::string(kDetailMax, 'a').c_str(),
                           network_detail(std::string(kDetailMax + 5, 'a')).c_str());
}

} // namespace

// Nothing to reset: every test builds its own values.
void setUp()
{
}
// Nothing to release.
void tearDown()
{
}


// The host of an https URL; another scheme or none gives empty.
void test_host_of()
{
  TEST_ASSERT_EQUAL_STRING("h", std::string(host_of("https://h/x")).c_str());
  TEST_ASSERT_EQUAL_STRING("h", std::string(host_of("https://h:443")).c_str());
  TEST_ASSERT_EQUAL_STRING("h", std::string(host_of("https://h")).c_str());
  TEST_ASSERT_TRUE(host_of("h/x").empty());
  TEST_ASSERT_TRUE(host_of("http://h/x").empty());
  TEST_ASSERT_TRUE(host_of("").empty());
}

// Time left: before, at and after the deadline.
void test_left_until()
{
  TEST_ASSERT_EQUAL_UINT32(5, left_until(105, 100));
  TEST_ASSERT_EQUAL_UINT32(0, left_until(100, 100));
  TEST_ASSERT_EQUAL_UINT32(0, left_until(95, 100));
}

// Write results: 0 and want-write wait for writable, want-read for readable, others nothing.
void test_want_again()
{
  constexpr int kRead = -0x6900;
  constexpr int kWrite = -0x6880;
  TEST_ASSERT_EQUAL(WriteAgain::Write, want_again(0, kRead, kWrite));
  TEST_ASSERT_EQUAL(WriteAgain::Write, want_again(kWrite, kRead, kWrite));
  TEST_ASSERT_EQUAL(WriteAgain::Read, want_again(kRead, kRead, kWrite));
  TEST_ASSERT_EQUAL(WriteAgain::None, want_again(10, kRead, kWrite));
  TEST_ASSERT_EQUAL(WriteAgain::None, want_again(-1, kRead, kWrite));
}


// The message of a Pushover request: every control character, quote, backslash and a Polish letter as JSON.stringify.
void test_message_escapes_as_json_stringify()
{
  const HttpRequest request = pushover_request(ChannelSettings{}, "Device", json_escape_cases::kText);
  const std::string expected = ",\"message\":" + std::string(json_escape_cases::kJson) + ",";
  TEST_ASSERT_NOT_EQUAL(std::string::npos, request.body.find(expected));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_szybkisms_requests_match_node);
  RUN_TEST(test_pushover_requests_match_node);
  RUN_TEST(test_check_requests_match_node);
  RUN_TEST(test_send_replies_match_node);
  RUN_TEST(test_check_details_match_node);
  RUN_TEST(test_channel_ready_matches_node);
  RUN_TEST(test_mqtt_channel_has_no_https_request);
  RUN_TEST(test_reply_body_is_bounded);
  RUN_TEST(test_json_value_count_is_bounded);
  RUN_TEST(test_detail_cut_inside_a_pair_ends_in_replacement);
  RUN_TEST(test_invalid_utf8_reply_is_decoded_with_replacement);
  RUN_TEST(test_json_nesting_is_bounded);
  RUN_TEST(test_json_lone_surrogate_reads_as_replacement);
  RUN_TEST(test_error_codes_are_the_shared_strings);
  RUN_TEST(test_redact_replaces_longest_first);
  RUN_TEST(test_redacted_reply_decides_on_the_raw_body);
  RUN_TEST(test_redacted_reply_finds_an_escaped_secret);
  RUN_TEST(test_redacted_text_body_is_cleaned);
  RUN_TEST(test_redacted_check_decides_on_the_raw_body);
  RUN_TEST(test_network_detail_folds_and_cuts);
  RUN_TEST(test_host_of);
  RUN_TEST(test_left_until);
  RUN_TEST(test_want_again);
  RUN_TEST(test_message_escapes_as_json_stringify);
  return UNITY_END();
}
