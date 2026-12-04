// Tests of lib/notify/notify_transport: generic notification and zteBridge order payloads, contract specs, refs,
// answer parsing and matching, and the delivery state machine (PUBACK, answer, busy/noAck retries, timeouts).
// Run: pio test -e native -f native/notify/test_notify_transport
#include <unity.h>

#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "notify_transport_fixture.h"
#include "notify_policy.h"
#include "notify_transport.h"

using namespace fixture;

namespace
{

// 2026-06-10 08:00:00 UTC.
constexpr int64_t kT0 = utc_ms(2026, 6, 10, 8, 0);
const ContractSpec &kGeneric = contract_spec(Contract::Generic, &kZteFormat);
const ContractSpec &kZte = contract_spec(Contract::ZteOrder, &kZteFormat);

// An alert of `count` critical faults F0.. with source s0.., first seen kT0.
Message alert(std::size_t count)
{
  Message message;
  message.severity = Severity::Critical;
  message.recipient = "ops";
  message.text = "Fixture KRYT 1: 10:00 brak";
  for (std::size_t i = 0; i < count; ++i)
  {
    MsgFault fault;
    fault.code = "F" + std::to_string(i);
    fault.source = "s" + std::to_string(i);
    fault.severity = Severity::Critical;
    fault.first_seen_ms = kT0;
    fault.since_ms = kT0;
    fault.text = "brak";
    message.faults.push_back(fault);
  }
  return message;
}

// The generic payload of `message` with ref r-1 at kT0.
std::string generic(const Message &message, uint8_t faults_max = 20)
{
  return notify_payload({ "r-1", "Fixture", message, kT0, faults_max });
}

// Fake port and transport of the current test.
FakePort s_port;

// The `ref` of the published payload `index`.
std::string ref_of(std::size_t index)
{
  JsonDocument doc;
  deserializeJson(doc, s_port.published.at(index).second);
  return doc["ref"].as<std::string>();
}

// Answer text for `ref`.
std::string answer_text(const std::string &ref, bool ok, const char *error = nullptr)
{
  std::string text = "{\"ref\":\"" + ref + "\",\"ok\":" + (ok ? "true" : "false");
  if (error != nullptr)
  {
    text += std::string(",\"error\":\"") + error + "\"";
  }
  return text + "}";
}

// Hands an answer text to `transport`.
void answer(Transport &transport, const std::string &text, int64_t wall_ms = kT0 + 5000)
{
  transport.on_answer(*parse_answer(text), wall_ms);
}

} // namespace

// Resets the fake port.
void setUp()
{
  s_port = FakePort();
}

// Nothing to clean up.
void tearDown()
{
}

// A fault message: every field of the generic contract in order.
void test_generic_fault_payload()
{
  TEST_ASSERT_EQUAL_STRING("{\"ref\":\"r-1\",\"name\":\"Fixture\",\"kind\":\"fault\",\"severity\":\"critical\","
                           "\"to\":\"ops\",\"text\":\"Fixture KRYT 1: 10:00 brak\",\"faults\":[{\"code\":\"F0\","
                           "\"severity\":\"critical\",\"text\":\"brak\",\"source\":\"s0\",\"since\":"
                           "\"2026-06-10T08:00:00.000Z\"}],\"more\":0,\"ts\":\"2026-06-10T08:00:00.000Z\"}",
                           generic(alert(1)).c_str());
}

// A recovery message without a recipient: kind recovery, `to` ''.
void test_generic_recovery_payload()
{
  Message message = alert(1);
  message.recovery = true;
  message.severity = Severity::Warning;
  message.recipient = "";
  message.faults[0].severity = Severity::Warning;
  TEST_ASSERT_EQUAL_STRING("{\"ref\":\"r-1\",\"name\":\"Fixture\",\"kind\":\"recovery\",\"severity\":\"warning\","
                           "\"to\":\"\",\"text\":\"Fixture KRYT 1: 10:00 brak\",\"faults\":[{\"code\":\"F0\","
                           "\"severity\":\"warning\",\"text\":\"brak\",\"source\":\"s0\",\"since\":"
                           "\"2026-06-10T08:00:00.000Z\"}],\"more\":0,\"ts\":\"2026-06-10T08:00:00.000Z\"}",
                           generic(message).c_str());
}

// A test message: kind test, severity '', no faults, more 0.
void test_generic_test_payload()
{
  Message message;
  message.test = true;
  message.recipient = "ops";
  message.text = "Test";
  TEST_ASSERT_EQUAL_STRING("{\"ref\":\"r-1\",\"name\":\"Fixture\",\"kind\":\"test\",\"severity\":\"\",\"to\":\"ops\","
                           "\"text\":\"Test\",\"faults\":[],\"more\":0,\"ts\":\"2026-06-10T08:00:00.000Z\"}",
                           generic(message).c_str());
}

// 21 faults: 20 listed, more 1; with faults max 5: 5 listed, more 16.
void test_generic_more()
{
  for (const auto &[max, listed, more] : { std::tuple<uint8_t, std::size_t, int>{ 20, 20, 1 }, { 5, 5, 16 } })
  {
    JsonDocument doc;
    deserializeJson(doc, generic(alert(21), max));
    TEST_ASSERT_EQUAL_UINT32(listed, doc["faults"].size());
    TEST_ASSERT_EQUAL_INT(more, doc["more"].as<int>());
    TEST_ASSERT_EQUAL_STRING(("F" + std::to_string(listed - 1)).c_str(),
                             doc["faults"][listed - 1]["code"].as<const char *>());
  }
}

// The zteBridge order: exactly to, text, ref on the fixed topic /internet/mc889/sms/send.
void test_order_payload_and_topic()
{
  const ContractSpec &spec = kZte;
  Transport transport("fix", 20);
  transport.start(spec, alert(3), "Fixture", false);
  TEST_ASSERT_FALSE(transport.poll(0, kT0, true, "/gw", s_port).has_value());
  TEST_ASSERT_EQUAL_UINT32(1, s_port.published.size());
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", s_port.published[0].first.c_str());
  TEST_ASSERT_EQUAL_STRING(
      ("{\"to\":\"ops\",\"text\":\"Fixture KRYT 1: 10:00 brak\",\"ref\":\"fix-" + std::to_string(kT0) + "-1\"}")
          .c_str(),
      s_port.published[0].second.c_str());
}

// Contract specs and the answer topics.
void test_contract_specs()
{
  TEST_ASSERT_EQUAL_STRING("/notify", kGeneric.send_topic);
  TEST_ASSERT_FALSE(kGeneric.answer_always);
  TEST_ASSERT_TRUE(kZte.answer_always);
  TEST_ASSERT_EQUAL_STRING("p/notify/result", answer_topic(kGeneric, "p").c_str());
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/sent", answer_topic(kZte, "p").c_str());
}

// The zteBridge topics are fixed (op. 2026-12-01): any prefix, also the product's and an empty one, is ignored for
// the order and the answer; the generic contract keeps the prefix.
void test_zte_topics_ignore_prefix()
{
  for (const char *prefix : { "esp-ep-display", "", "/internet/mc889", "gw" })
  {
    s_port = FakePort();
    Transport transport("fix", 20);
    transport.start(kZte, alert(1), "Fixture", false);
    TEST_ASSERT_FALSE(transport.poll(0, kT0, true, prefix, s_port).has_value());
    TEST_ASSERT_EQUAL_UINT32(1, s_port.published.size());
    TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", s_port.published[0].first.c_str());
    TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", send_topic(kZte, prefix).c_str());
    TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/sent", answer_topic(kZte, prefix).c_str());
  }
  TEST_ASSERT_EQUAL_STRING("esp-ep-display/notify", send_topic(kGeneric, "esp-ep-display").c_str());
  TEST_ASSERT_EQUAL_STRING("esp-ep-display/notify/result", answer_topic(kGeneric, "esp-ep-display").c_str());
}

// is_answer_topic: the generic answer level at the end of any topic; the fixed zteBridge answer topic only with the
// format compiled in; nothing else (a scene topic, the order topic, an empty topic).
void test_is_answer_topic()
{
  TEST_ASSERT_TRUE(is_answer_topic("esp-ep-display/notify/result", &kZteFormat));
  TEST_ASSERT_TRUE(is_answer_topic("/notify/result", nullptr));
  TEST_ASSERT_TRUE(is_answer_topic("/internet/mc889/sms/sent", &kZteFormat));
  TEST_ASSERT_FALSE(is_answer_topic("/internet/mc889/sms/sent", nullptr));
  TEST_ASSERT_FALSE(is_answer_topic("/internet/mc889/sms/send", &kZteFormat));
  TEST_ASSERT_FALSE(is_answer_topic("gw/sms/sent", &kZteFormat));
  TEST_ASSERT_FALSE(is_answer_topic("home/weather/temp", &kZteFormat));
  TEST_ASSERT_FALSE(is_answer_topic("notify/result", &kZteFormat));
  TEST_ASSERT_FALSE(is_answer_topic("", &kZteFormat));
}

// make_ref: <slug>-<ms>-<n>, cut to 64 characters.
void test_make_ref()
{
  TEST_ASSERT_EQUAL_STRING("fix-1781078400000-7", make_ref("fix", 1781078400000, 7).c_str());
  const std::string slug(60, 'a');
  const std::string ref = make_ref(slug, 1781078400000, 7);
  TEST_ASSERT_EQUAL_UINT32(64, ref.size());
  TEST_ASSERT_EQUAL_STRING((slug + "-178").c_str(), ref.c_str());
}

// parse_answer: valid, not JSON, missing ref or ok, field cut at 200, recipients without the number.
void test_parse_answer()
{
  const std::optional<Answer> full =
      parse_answer("{\"ref\":\"r\",\"ok\":false,\"error\":\"unknownRecipient\",\"detail\":\"d\",\"recipients\":"
                   "[{\"id\":\"ops\",\"channel\":\"sms\",\"status\":\"failed\",\"hint\":\"h\",\"detail\":\"x\","
                   "\"number\":\"+48000\"},5]}");
  TEST_ASSERT_TRUE(full.has_value());
  TEST_ASSERT_EQUAL_STRING("r", full->ref.c_str());
  TEST_ASSERT_FALSE(full->ok);
  TEST_ASSERT_EQUAL_STRING("unknownRecipient", full->error.c_str());
  TEST_ASSERT_EQUAL_STRING("d", full->detail.c_str());
  TEST_ASSERT_EQUAL_UINT32(1, full->recipients.size());
  const AnswerRecipient &r = full->recipients[0];
  TEST_ASSERT_EQUAL_STRING("ops|sms|failed|h|x", (r.id + "|" + r.channel + "|" + r.status + "|" + r.hint + "|" +
                                                  r.detail).c_str());
  TEST_ASSERT_FALSE(parse_answer("not json").has_value());
  TEST_ASSERT_FALSE(parse_answer("{\"ok\":true}").has_value());
  TEST_ASSERT_FALSE(parse_answer("{\"ref\":\"r\"}").has_value());
  TEST_ASSERT_FALSE(parse_answer("{\"ref\":\"r\",\"ok\":1}").has_value());
  const std::optional<Answer> cut =
      parse_answer("{\"ref\":\"r\",\"ok\":true,\"error\":5,\"detail\":\"" + std::string(250, 'x') + "\"}");
  TEST_ASSERT_EQUAL_STRING("", cut->error.c_str());
  TEST_ASSERT_EQUAL_STRING(std::string(200, 'x').c_str(), cut->detail.c_str());
}

// answer_outcome: busy, the configuration errors, ok, not sent.
void test_answer_outcome()
{
  Answer a;
  a.error = "busy";
  TEST_ASSERT_TRUE(answer_outcome(a) == Outcome::Busy);
  for (const char *code : { "unknownRecipient", "sendDisabled", "invalidOrder", "emptyText", "textTooLong" })
  {
    a.error = code;
    TEST_ASSERT_TRUE(answer_outcome(a) == Outcome::ConfigError);
  }
  a.error = "";
  a.ok = true;
  TEST_ASSERT_TRUE(answer_outcome(a) == Outcome::Sent);
  a.ok = false;
  a.error = "modem";
  TEST_ASSERT_TRUE(answer_outcome(a) == Outcome::NotSent);
}

// Generic without await_answer: sent at the PUBACK.
void test_generic_sent_at_puback()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  TEST_ASSERT_FALSE(transport.poll(0, kT0, true, "p", s_port).has_value());
  TEST_ASSERT_EQUAL_STRING("p/notify", s_port.published[0].first.c_str());
  TEST_ASSERT_FALSE(transport.poll(100, kT0, true, "p", s_port).has_value());
  s_port.acks.insert(0);
  const std::optional<SendResult> result = transport.poll(200, kT0, true, "p", s_port);
  TEST_ASSERT_TRUE(result.has_value());
  TEST_ASSERT_TRUE(result->outcome == Outcome::Sent);
  TEST_ASSERT_TRUE(result->acked);
  TEST_ASSERT_EQUAL_INT(1, result->attempts);
  TEST_ASSERT_FALSE(result->answered_ms.has_value());
  TEST_ASSERT_FALSE(transport.poll(300, kT0, true, "p", s_port).has_value());
}

// zteBridge waits for the answer even without await_answer; answer matched by ref, other ref ignored.
void test_zte_waits_for_answer()
{
  const ContractSpec &spec = kZte;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  transport.poll(0, kT0, true, "p", s_port);
  s_port.ack_all = true;
  TEST_ASSERT_FALSE(transport.poll(100, kT0, true, "p", s_port).has_value());
  answer(transport, answer_text("other", true));
  TEST_ASSERT_FALSE(transport.poll(200, kT0, true, "p", s_port).has_value());
  transport.on_answer(*parse_answer("{\"ref\":\"" + ref_of(0) +
                                    "\",\"ok\":true,\"detail\":\"ok\",\"recipients\":[{\"id\":\"ops\"}]}"),
                      kT0 + 7000);
  const std::optional<SendResult> result = transport.poll(300, kT0, true, "p", s_port);
  TEST_ASSERT_TRUE(result->outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_STRING("ok", result->detail.c_str());
  TEST_ASSERT_EQUAL_UINT32(1, result->recipients.size());
  TEST_ASSERT_EQUAL_INT64(kT0 + 7000, *result->answered_ms);
}

// An answer before the PUBACK counts as the acknowledgement.
void test_answer_before_puback()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", true);
  transport.poll(0, kT0, true, "p", s_port);
  answer(transport, answer_text(ref_of(0), true));
  const std::optional<SendResult> result = transport.poll(100, kT0, true, "p", s_port);
  TEST_ASSERT_TRUE(result->outcome == Outcome::Sent);
  TEST_ASSERT_TRUE(result->acked);
}

// An answer without await_answer (generic) is ignored.
void test_answer_ignored_without_await()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  transport.poll(0, kT0, true, "p", s_port);
  answer(transport, answer_text(ref_of(0), false, "busy"));
  s_port.ack_all = true;
  TEST_ASSERT_TRUE(transport.poll(100, kT0, true, "p", s_port)->outcome == Outcome::Sent);
}

// busy: retried after 60 s with a new ref, at most 3 retries, then busy with 4 attempts.
void test_busy_retries_then_busy()
{
  const ContractSpec &spec = kZte;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  s_port.ack_all = true;
  int64_t t = 0;
  for (int attempt = 0; attempt < 4; ++attempt)
  {
    TEST_ASSERT_FALSE(transport.poll(t, kT0 + t, true, "p", s_port).has_value());
    answer(transport, answer_text(ref_of(attempt), false, "busy"));
    const std::optional<SendResult> result = transport.poll(t + 10, kT0 + t, true, "p", s_port);
    if (attempt < 3)
    {
      TEST_ASSERT_FALSE(result.has_value());
      const std::optional<Transport::RetryNote> note = transport.take_retry();
      TEST_ASSERT_EQUAL_STRING(ref_of(attempt).c_str(), note->ref.c_str());
      TEST_ASSERT_TRUE(note->outcome == Outcome::Busy);
      TEST_ASSERT_FALSE(transport.take_retry().has_value());
      TEST_ASSERT_FALSE(transport.poll(t + 10 + kRetryDelayMs - 1, kT0, true, "p", s_port).has_value());
      TEST_ASSERT_EQUAL_UINT32(attempt + 1, s_port.published.size());
      t += 10 + kRetryDelayMs;
    }
    else
    {
      TEST_ASSERT_TRUE(result->outcome == Outcome::Busy);
      TEST_ASSERT_EQUAL_INT(4, result->attempts);
      TEST_ASSERT_EQUAL_STRING("busy", result->error.c_str());
    }
  }
  TEST_ASSERT_NOT_EQUAL(0, ref_of(0).compare(ref_of(1)));
}

// No PUBACK in 10 s: retried, ends noAck after 4 attempts, not acked.
void test_no_puback_retries_then_no_ack()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  int64_t t = 0;
  std::optional<SendResult> result;
  for (int attempt = 0; attempt < 4; ++attempt)
  {
    transport.poll(t, kT0, true, "p", s_port);
    TEST_ASSERT_FALSE(transport.poll(t + kAckTimeoutMs - 1, kT0, true, "p", s_port).has_value());
    result = transport.poll(t + kAckTimeoutMs, kT0, true, "p", s_port);
    t += kAckTimeoutMs + kRetryDelayMs;
  }
  TEST_ASSERT_TRUE(result->outcome == Outcome::NoAck);
  TEST_ASSERT_FALSE(result->acked);
  TEST_ASSERT_EQUAL_INT(4, result->attempts);
  TEST_ASSERT_EQUAL_UINT32(4, s_port.published.size());
}

// No connection and a refused publish: retried without publishing, ends noAck.
void test_no_connection_retries()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", false);
  std::optional<SendResult> result;
  for (int attempt = 0; attempt < 4; ++attempt)
  {
    s_port.refuse = attempt % 2 == 1;
    result = transport.poll(attempt * kRetryDelayMs, kT0, attempt % 2 == 1, "p", s_port);
    TEST_ASSERT_EQUAL(attempt < 3, transport.take_retry().has_value());
  }
  TEST_ASSERT_TRUE(result->outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_INT(4, result->attempts);
  TEST_ASSERT_EQUAL_UINT32(0, s_port.published.size());
}

// A configuration error and not-sent end at once, without a retry.
void test_config_error_and_not_sent_not_retried()
{
  for (const auto &[error, outcome] : { std::pair<const char *, Outcome>{ "sendDisabled", Outcome::ConfigError },
                                        { "modem", Outcome::NotSent } })
  {
    s_port = FakePort();
    s_port.ack_all = true;
    const ContractSpec &spec = kZte;
    Transport transport("fix", 20);
    transport.start(spec, alert(1), "Fixture", false);
    transport.poll(0, kT0, true, "p", s_port);
    answer(transport, answer_text(ref_of(0), false, error));
    const std::optional<SendResult> result = transport.poll(10, kT0, true, "p", s_port);
    TEST_ASSERT_TRUE(result->outcome == outcome);
    TEST_ASSERT_EQUAL_STRING(error, result->error.c_str());
    TEST_ASSERT_EQUAL_INT(1, result->attempts);
    TEST_ASSERT_FALSE(transport.take_retry().has_value());
  }
}

// No answer in 90 s: timeout, no retry, acked.
void test_answer_timeout()
{
  const ContractSpec &spec = kGeneric;
  Transport transport("fix", 20);
  transport.start(spec, alert(1), "Fixture", true);
  s_port.ack_all = true;
  transport.poll(0, kT0, true, "p", s_port);
  transport.poll(10, kT0, true, "p", s_port);
  TEST_ASSERT_FALSE(transport.poll(10 + kAnswerTimeoutMs - 1, kT0, true, "p", s_port).has_value());
  const std::optional<SendResult> result = transport.poll(10 + kAnswerTimeoutMs, kT0, true, "p", s_port);
  TEST_ASSERT_TRUE(result->outcome == Outcome::Timeout);
  TEST_ASSERT_TRUE(result->acked);
  TEST_ASSERT_EQUAL_INT(1, result->attempts);
  TEST_ASSERT_FALSE(transport.take_retry().has_value());
}

// Outcome names.
void test_outcome_names()
{
  std::string names;
  for (const Outcome outcome : { Outcome::Sent, Outcome::ConfigError, Outcome::NotSent, Outcome::Timeout,
                                 Outcome::Busy, Outcome::NoAck })
  {
    names += std::string(outcome_name(outcome)) + ",";
  }
  TEST_ASSERT_EQUAL_STRING("sent,configError,notSent,timeout,busy,noAck,", names.c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_generic_fault_payload);
  RUN_TEST(test_generic_recovery_payload);
  RUN_TEST(test_generic_test_payload);
  RUN_TEST(test_generic_more);
  RUN_TEST(test_order_payload_and_topic);
  RUN_TEST(test_zte_topics_ignore_prefix);
  RUN_TEST(test_is_answer_topic);
  RUN_TEST(test_contract_specs);
  RUN_TEST(test_make_ref);
  RUN_TEST(test_parse_answer);
  RUN_TEST(test_answer_outcome);
  RUN_TEST(test_generic_sent_at_puback);
  RUN_TEST(test_zte_waits_for_answer);
  RUN_TEST(test_answer_before_puback);
  RUN_TEST(test_answer_ignored_without_await);
  RUN_TEST(test_busy_retries_then_busy);
  RUN_TEST(test_no_puback_retries_then_no_ack);
  RUN_TEST(test_no_connection_retries);
  RUN_TEST(test_config_error_and_not_sent_not_retried);
  RUN_TEST(test_answer_timeout);
  RUN_TEST(test_outcome_names);
  return UNITY_END();
}
