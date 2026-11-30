// Tests of lib/notify/notify_policy Policy: aggregation, windows (1 and 4, over midnight, DST days), repeat and
// flapping, caps with the marker and the day roll, piggyback, selection, recipient and path, held/silenced, recovery
// on (config A) and off (config B), refund, test message, restart through the state JSON, JSON forms.
// Run: pio test -e native -f native/notify/test_notify_policy
#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "notify_fixture.h"
#include "notify_policy.h"

using namespace fixture;

namespace
{

// 2026-06-10 10:00 local (CEST): every default window is open.
constexpr int64_t kT0 = utc_ms(2026, 6, 10, 8, 0);

// Settings of the current test.
Settings s_settings;

// Decimal text of a number.
std::string num(int64_t value)
{
  return std::to_string(value);
}

// JSON text of a queue.
std::string queue_json(const std::vector<QueueEntry> &queue)
{
  JsonDocument doc;
  queue_to_json(queue, doc.to<JsonArray>());
  std::string out;
  serializeJson(doc, out);
  return out;
}

// JSON text of a state.
std::string state_json(const State &state)
{
  JsonDocument doc;
  state_to_json(state, doc.to<JsonObject>());
  std::string out;
  serializeJson(doc, out);
  return out;
}

// JSON text of a message.
std::string message_json(const Message &message)
{
  JsonDocument doc;
  message_to_json(message, doc.to<JsonObject>());
  std::string out;
  serializeJson(doc, out);
  return out;
}

// One queue entry as JSON.
std::string entry(const char *code, const char *source, const char *severity, const char *reason,
                  const std::string &due, bool recovery = false)
{
  return std::string("{\"code\":\"") + code + "\",\"source\":\"" + source + "\",\"severity\":\"" + severity +
         "\",\"reason\":\"" + reason + "\",\"dueMs\":" + due + ",\"recovery\":" + (recovery ? "true" : "false") + "}";
}

// The critical fault `LINK_DOWN|a` first seen at kT0.
Fault link_a()
{
  return fault("LINK_DOWN", "a", kT0);
}

// Config A state after the first message of link_a at kT0 + 60 s; that message in `sent`.
State after_first_a(Message &sent)
{
  const StepResult first = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  StepResult second = PolicyA::step({ link_a() }, s_settings, first.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, second.messages.size());
  sent = second.messages[0];
  return second.state;
}

// Config B state after the first message of link_a at kT0 + 60 s.
State after_first_b(Message &sent)
{
  const StepResult first = PolicyB::step({ link_a() }, s_settings, {}, kT0, true, true);
  StepResult second = PolicyB::step({ link_a() }, s_settings, first.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, second.messages.size());
  sent = second.messages[0];
  return second.state;
}

} // namespace

// Settings of config A with the recipient "ops".
void setUp()
{
  s_settings = settings_with(kConfigA, "ops");
}

// Nothing to clean up.
void tearDown()
{
}

// No faults: no message, no queue.
void test_no_faults_no_message()
{
  const StepResult r = PolicyA::step({}, s_settings, {}, kT0, true, true);
  TEST_ASSERT_TRUE(r.messages.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r.queue).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-06-10", r.state.day.c_str());
}

// A fault cleared within its gather window is never sent.
void test_cleared_within_gather()
{
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_TRUE(r1.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "gather", num(kT0 + kMinute)) + "]").c_str(),
                           queue_json(r1.queue).c_str());
  const StepResult r2 = PolicyA::step({}, s_settings, r1.state, kT0 + 30 * kSecond, true, true);
  const StepResult r3 = PolicyA::step({}, s_settings, r2.state, kT0 + 61 * kSecond, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_TRUE(r3.messages.empty());
  TEST_ASSERT_TRUE(r3.state.pending.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r3.queue).c_str());
}

// Several faults of one severity within the gather window go in one message.
void test_several_faults_one_message()
{
  const Fault b = fault("LINK_DOWN", "b", kT0 + 10 * kSecond);
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step({ link_a(), b }, s_settings, r1.state, kT0 + 10 * kSecond, true, true);
  const StepResult r3 = PolicyA::step({ link_a(), b }, s_settings, r2.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_size_t(1, r3.messages.size());
  const Message &m = r3.messages[0];
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 2: 10:00 brak polaczenia [a]; 10:00 brak polaczenia [b]", m.text.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", m.recipient.c_str());
  TEST_ASSERT_FALSE(m.cap_reached);
  TEST_ASSERT_EQUAL_size_t(2, m.faults.size());
  TEST_ASSERT_EQUAL_INT64(1, r3.state.counts[0]);
  TEST_ASSERT_EQUAL_INT64(1, r3.state.total);
}

// One window: outside the error hours the fault waits until 07:00 local, then goes.
void test_window_one_waits_for_hours()
{
  const int64_t t = utc_ms(2026, 6, 10, 21, 0); // 23:00 local
  const Fault m = fault("MODULE_LOST", "m", t);
  const StepResult r1 = PolicyA::step({ m }, s_settings, {}, t, true, true);
  const StepResult r2 = PolicyA::step({ m }, s_settings, r1.state, t + 5 * kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("MODULE_LOST", "m", "error", "hours", num(utc_ms(2026, 6, 11, 5, 0))) + "]").c_str(),
      queue_json(r2.queue).c_str());
  const StepResult r3 = PolicyA::step({ m }, s_settings, r2.state, utc_ms(2026, 6, 11, 5, 0), true, true);
  TEST_ASSERT_EQUAL_size_t(1, r3.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture BLAD 1: 23:00 modul niedostepny [m]", r3.messages[0].text.c_str());
}

// A window count above the product's number uses only the product's windows (A: the first).
void test_window_count_above_config()
{
  SeveritySettings &error = s_settings.severities[rank(Severity::Error)];
  error.windows[0] = { 60, 120 };
  error.windows[1] = { 0, 1440 };
  error.window_count = 2;
  error.gather_s = 0;
  const StepResult r = PolicyA::step({ fault("MODULE_LOST", "m", kT0) }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_TRUE(r.messages.empty());
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("MODULE_LOST", "m", "error", "hours", num(utc_ms(2026, 6, 10, 23, 0))) + "]").c_str(),
      queue_json(r.queue).c_str());
}

// No window: the fault waits for hours with no due time.
void test_window_count_zero()
{
  SeveritySettings &error = s_settings.severities[rank(Severity::Error)];
  error.window_count = 0;
  error.gather_s = 0;
  const StepResult r = PolicyA::step({ fault("MODULE_LOST", "m", kT0) }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_TRUE(r.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("MODULE_LOST", "m", "error", "hours", "null") + "]").c_str(),
                           queue_json(r.queue).c_str());
}

// Four windows (B): inside any one the message goes, between them the queue names the next start.
void test_windows_four()
{
  s_settings = settings_with(kConfigB, "ops");
  SeveritySettings &error = s_settings.severities[rank(Severity::Error)];
  error.windows = { { { 60, 120 }, { 600, 660 }, { 900, 960 }, { 1260, 1320 } } };
  error.window_count = 4;
  error.gather_s = 0;
  const StepResult open = PolicyB::step({ fault("MODULE_LOST", "m", kT0) }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_EQUAL_size_t(1, open.messages.size());
  const int64_t between = utc_ms(2026, 6, 10, 9, 30); // 11:30 local
  const StepResult closed =
      PolicyB::step({ fault("MODULE_LOST", "n", between) }, s_settings, {}, between, true, true);
  TEST_ASSERT_TRUE(closed.messages.empty());
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("MODULE_LOST", "n", "error", "hours", num(utc_ms(2026, 6, 10, 13, 0))) + "]").c_str(),
      queue_json(closed.queue).c_str());
}

// A window over midnight is open at 23:00 and closed at noon.
void test_window_over_midnight()
{
  SeveritySettings &warning = s_settings.severities[rank(Severity::Warning)];
  warning.windows[0] = { 1320, 360 };
  warning.gather_s = 0;
  const int64_t night = utc_ms(2026, 6, 10, 21, 0);
  const StepResult r1 = PolicyA::step({ fault("SENSOR_SLOW", "s", night) }, s_settings, {}, night, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r1.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: 23:00 czujnik wolny [s]", r1.messages[0].text.c_str());
  const int64_t noon = utc_ms(2026, 6, 10, 10, 0);
  const StepResult r2 = PolicyA::step({ fault("SENSOR_SLOW", "s", noon) }, s_settings, {}, noon, true, true);
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("SENSOR_SLOW", "s", "warning", "hours", num(utc_ms(2026, 6, 10, 20, 0))) + "]").c_str(),
      queue_json(r2.queue).c_str());
}

// Spring DST day: a window starting in the missing hour is due one hour late and opens after the change.
void test_window_dst_spring()
{
  SeveritySettings &warning = s_settings.severities[rank(Severity::Warning)];
  warning.windows[0] = { 150, 210 };
  warning.gather_s = 0;
  const int64_t t = utc_ms(2026, 3, 29, 0, 0); // 01:00 CET
  const Fault s = fault("SENSOR_SLOW", "s", t);
  const StepResult r1 = PolicyA::step({ s }, s_settings, {}, t, true, true);
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("SENSOR_SLOW", "s", "warning", "hours", num(utc_ms(2026, 3, 29, 1, 30))) + "]").c_str(),
      queue_json(r1.queue).c_str());
  const StepResult r2 = PolicyA::step({ s }, s_settings, r1.state, utc_ms(2026, 3, 29, 1, 0), true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: 01:00 czujnik wolny [s]", r2.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_STRING("2026-03-29", r2.state.day.c_str());
}

// Autumn DST day: a window at 02:00 local is due at the first 02:00 (CEST).
void test_window_dst_autumn()
{
  SeveritySettings &warning = s_settings.severities[rank(Severity::Warning)];
  warning.windows[0] = { 120, 150 };
  warning.gather_s = 0;
  const int64_t t = utc_ms(2026, 10, 24, 23, 30); // 01:30 CEST
  const Fault s = fault("SENSOR_SLOW", "s", t);
  const StepResult r1 = PolicyA::step({ s }, s_settings, {}, t, true, true);
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("SENSOR_SLOW", "s", "warning", "hours", num(utc_ms(2026, 10, 25, 0, 0))) + "]").c_str(),
      queue_json(r1.queue).c_str());
  const StepResult r2 = PolicyA::step({ s }, s_settings, r1.state, utc_ms(2026, 10, 25, 0, 0), true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: 01:30 czujnik wolny [s]", r2.messages[0].text.c_str());
}

// Repeat interval: a fault that clears and comes back within it waits for the interval (flapping), then goes again.
void test_repeat_interval_and_flapping()
{
  s_settings = settings_with(kConfigB, "ops");
  Message first;
  const State s1 = after_first_b(first);
  const StepResult r1 = PolicyB::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  const Fault back = fault("LINK_DOWN", "a", kT0 + 10 * kMinute);
  const StepResult r2 = PolicyB::step({ back }, s_settings, r1.state, kT0 + 10 * kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  const int64_t due = kT0 + kMinute + 2 * kHour;
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "repeat", num(due)) + "]").c_str(),
                           queue_json(r2.queue).c_str());
  const StepResult r3 = PolicyB::step({ back }, s_settings, r2.state, due, true, true);
  TEST_ASSERT_TRUE(r3.messages.empty());
  const StepResult r4 = PolicyB::step({ back }, s_settings, r3.state, due + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r4.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 10:10 brak polaczenia [a]", r4.messages[0].text.c_str());
}

// Repeat "never": one message per occurrence; a new occurrence is sent again.
void test_repeat_never_once_per_occurrence()
{
  s_settings = settings_with(kConfigB, "ops");
  const Fault s = fault("SENSOR_SLOW", "s", kT0);
  const StepResult r1 = PolicyB::step({ s }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyB::step({ s }, s_settings, r1.state, kT0 + 15 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  const StepResult r3 = PolicyB::step({ s }, s_settings, r2.state, kT0 + 5 * kHour, true, true);
  TEST_ASSERT_TRUE(r3.messages.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r3.queue).c_str());
  const StepResult r4 = PolicyB::step({}, s_settings, r3.state, kT0 + 5 * kHour + kMinute, true, true);
  TEST_ASSERT_TRUE(r4.state.notified.empty());
  const Fault again = fault("SENSOR_SLOW", "s", kT0 + 6 * kHour);
  const StepResult r5 = PolicyB::step({ again }, s_settings, r4.state, kT0 + 6 * kHour, true, true);
  const StepResult r6 = PolicyB::step({ again }, s_settings, r5.state, kT0 + 6 * kHour + 15 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r6.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: 16:00 czujnik wolny [s]", r6.messages[0].text.c_str());
}

// Repeat "never", record still open: the fault re-raised with a new first-seen time (a restart) is the same
// occurrence; no message, the record adopts the new time.
void test_repeat_never_reraised_open_fault_is_same_occurrence()
{
  s_settings.severities[rank(Severity::Critical)].repeat_s = 0;
  Message first;
  const State s1 = after_first_a(first);
  const Fault reraised = fault("LINK_DOWN", "a", kT0 + kHour);
  const StepResult r1 = PolicyA::step({ reraised }, s_settings, s1, kT0 + kHour, true, true);
  const StepResult r2 = PolicyA::step({ reraised }, s_settings, r1.state, kT0 + kHour + 5 * kMinute, true, true);
  TEST_ASSERT_TRUE(r1.messages.empty());
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r2.queue).c_str());
  TEST_ASSERT_EQUAL_INT64(kT0 + kHour, r2.state.notified.at("LINK_DOWN|a").first_seen_ms);
  TEST_ASSERT_EQUAL_INT64(kT0 + kMinute, r2.state.notified.at("LINK_DOWN|a").sent_ms);
}

// Repeat "never", recovery recorded: the fault coming back with a new first-seen time is a new occurrence and is sent.
void test_repeat_never_after_recovery_is_new_occurrence()
{
  s_settings.severities[rank(Severity::Critical)].repeat_s = 0;
  Message first;
  const State s1 = after_first_a(first);
  const StepResult r1 = PolicyA::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  const StepResult r2 = PolicyA::step({}, s_settings, r1.state, kT0 + 6 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_NOT_EQUAL(0, r2.state.notified.at("LINK_DOWN|a").recovered_ms);
  const Fault back = fault("LINK_DOWN", "a", kT0 + kHour);
  const StepResult r3 = PolicyA::step({ back }, s_settings, r2.state, kT0 + kHour, true, true);
  const StepResult r4 = PolicyA::step({ back }, s_settings, r3.state, kT0 + kHour + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r3.messages.size() + r4.messages.size());
  const Message &sent = r3.messages.empty() ? r4.messages[0] : r3.messages[0];
  TEST_ASSERT_FALSE(sent.recovery);
}

// Severity cap: the last allowed message carries the marker, nothing more that day, counters reset next local day.
void test_severity_cap_and_day_roll()
{
  SeveritySettings &critical = s_settings.severities[rank(Severity::Critical)];
  critical.daily_cap = 2;
  critical.gather_s = 0;
  const Fault b = fault("LINK_DOWN", "b", kT0 + kMinute);
  const Fault c = fault("LINK_DOWN", "c", kT0 + 2 * kMinute);
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_FALSE(r1.messages[0].cap_reached);
  const StepResult r2 = PolicyA::step({ link_a(), b }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 10:01 brak polaczenia [b] (limit dzienny)", r2.messages[0].text.c_str());
  TEST_ASSERT_TRUE(r2.messages[0].cap_reached);
  const StepResult r3 = PolicyA::step({ link_a(), b, c }, s_settings, r2.state, kT0 + 2 * kMinute, true, true);
  TEST_ASSERT_TRUE(r3.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "repeat", num(kT0 + 2 * kHour)) + "," +
                            entry("LINK_DOWN", "b", "critical", "repeat", num(kT0 + kMinute + 2 * kHour)) + "," +
                            entry("LINK_DOWN", "c", "critical", "cap", "null") + "]")
                               .c_str(),
                           queue_json(r3.queue).c_str());
  const int64_t midnight = utc_ms(2026, 6, 10, 22, 0); // 00:00 local 2026-06-11
  const StepResult r4 = PolicyA::step({ link_a(), b, c }, s_settings, r3.state, midnight, true, true);
  TEST_ASSERT_EQUAL_STRING("2026-06-11", r4.state.day.c_str());
  TEST_ASSERT_EQUAL_size_t(1, r4.messages.size());
  // a and b are due again too: their repeat interval passed.
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 3: 10:00 brak polaczenia [a]; 10:01 brak polaczenia [b]; "
                           "10:02 brak polaczenia [c]",
                           r4.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_INT64(1, r4.state.counts[0]);
}

// The day of the counters rolls at local midnight across the spring DST change.
void test_day_roll_across_dst()
{
  State state;
  state.day = "2026-03-28";
  state.counts = { 3, 0, 0 };
  state.total = 3;
  const StepResult before = PolicyA::step({}, s_settings, state, utc_ms(2026, 3, 28, 22, 59), true, true);
  TEST_ASSERT_EQUAL_INT64(3, before.state.total);
  const StepResult after = PolicyA::step({}, s_settings, before.state, utc_ms(2026, 3, 28, 23, 0), true, true);
  TEST_ASSERT_EQUAL_STRING("2026-03-29", after.state.day.c_str());
  TEST_ASSERT_EQUAL_INT64(0, after.state.total);
  TEST_ASSERT_EQUAL_INT64(0, after.state.counts[0]);
}

// Global cap: its last message carries the marker, then every severity waits for the cap.
void test_global_cap()
{
  s_settings.daily_cap = 1;
  s_settings.severities[rank(Severity::Critical)].gather_s = 0;
  s_settings.severities[rank(Severity::Error)].gather_s = 0;
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 10:00 brak polaczenia [a] (limit dzienny)", r1.messages[0].text.c_str());
  const Fault m = fault("MODULE_LOST", "m", kT0 + kMinute);
  const StepResult r2 = PolicyA::step({ link_a(), m }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "repeat", num(kT0 + 2 * kHour)) + "," +
                            entry("MODULE_LOST", "m", "error", "cap", "null") + "]")
                               .c_str(),
                           queue_json(r2.queue).c_str());
}

// Piggyback: a waiting lower fault joins, counts only the highest cap, starts its timer.
void test_piggyback()
{
  const Fault s = fault("SENSOR_SLOW", "s", kT0);
  const StepResult r1 = PolicyA::step({ link_a(), s }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step({ link_a(), s }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 2: 10:00 brak polaczenia [a]; 10:00 czujnik wolny [s]",
                           r2.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_INT64(1, r2.state.counts[0]);
  TEST_ASSERT_EQUAL_INT64(0, r2.state.counts[2]);
  TEST_ASSERT_EQUAL_INT64(1, r2.state.total);
  TEST_ASSERT_EQUAL_INT64(kT0 + kMinute, r2.state.notified.at("SENSOR_SLOW|s").sent_ms);
  TEST_ASSERT_TRUE(r2.state.pending.empty());
  const StepResult r3 = PolicyA::step({ link_a(), s }, s_settings, r2.state, kT0 + 20 * kMinute, true, true);
  TEST_ASSERT_TRUE(r3.messages.empty());
}

// Piggyback across severities: one recipient for all, so every lower waiting fault with open hours joins.
void test_piggyback_every_lower()
{
  const std::vector<Fault> faults = { link_a(), fault("MODULE_LOST", "m", kT0), fault("SENSOR_SLOW", "s", kT0) };
  const StepResult r1 = PolicyA::step(faults, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step(faults, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 3: 10:00 brak polaczenia [a]; 10:00 modul niedostepny [m]; "
                           "10:00 czujnik wolny [s]",
                           r2.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", r2.messages[0].recipient.c_str());
  TEST_ASSERT_TRUE(r2.state.pending.empty());
}

// A code switched off, a never code and an unknown code are not sent; a changed severity uses its new tag.
void test_disabled_code_and_changed_severity()
{
  s_settings.codes["LINK_DOWN"] = { false, Severity::Critical };
  s_settings.codes["SENSOR_SLOW"] = { true, Severity::Critical };
  const std::vector<Fault> faults = { link_a(), fault("SENSOR_SLOW", "s", kT0), fault("INFO_EVENT", "i", kT0),
                                      fault("NOPE", "n", kT0) };
  const StepResult r1 = PolicyA::step(faults, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step(faults, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 10:00 czujnik wolny [s]", r2.messages[0].text.c_str());
  TEST_ASSERT_EQUAL(Severity::Never, effective_severity(kCatalogue, "LINK_DOWN", s_settings));
}

// A code with default_enabled false sends nothing until the admin enables it.
void test_default_disabled_code()
{
  const Fault o = fault("OPT_IN", "o", kT0);
  const StepResult r1 = PolicyA::step({ o }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step({ o }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r2.queue).c_str());
  s_settings.codes["OPT_IN"] = { true, Severity::Critical };
  const StepResult r3 = PolicyA::step({ o }, s_settings, r2.state, kT0 + 2 * kMinute, true, true);
  const StepResult r4 = PolicyA::step({ o }, s_settings, r3.state, kT0 + 3 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r4.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 10:00 opcjonalny [o]", r4.messages[0].text.c_str());
}

// A severity switched off sends nothing.
void test_severity_disabled()
{
  s_settings.severities[rank(Severity::Error)].enabled = false;
  const StepResult r = PolicyA::step({ fault("MODULE_LOST", "m", kT0) }, s_settings, {}, kT0, true, true);
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r.queue).c_str());
  TEST_ASSERT_TRUE(r.state.pending.empty());
}

// Master switch off: nothing waits, nothing is sent.
void test_master_switch_off()
{
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  s_settings.enabled = false;
  const StepResult r2 = PolicyA::step({ link_a() }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_TRUE(r2.state.pending.empty());
  TEST_ASSERT_FALSE(r2.state.gather[0].has_value());
  TEST_ASSERT_TRUE(r2.missing_recipient.empty());
}

// Config A without recipient: the faults wait for the recipient and the warning names every enabled severity.
void test_not_configured_recipient_required()
{
  s_settings = defaults(kConfigA);
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step({ link_a() }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "recipient", "null") + "]").c_str(),
                           queue_json(r2.queue).c_str());
  TEST_ASSERT_EQUAL_size_t(3, r2.missing_recipient.size());
  TEST_ASSERT_EQUAL(Severity::Critical, r2.missing_recipient[0]);
  TEST_ASSERT_EQUAL(Severity::Warning, r2.missing_recipient[2]);
}

// Config B without recipient: the message goes with an empty recipient and no warning.
void test_not_configured_recipient_optional()
{
  s_settings = defaults(kConfigB);
  const StepResult r1 = PolicyB::step({ link_a() }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyB::step({ link_a() }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_EQUAL_STRING("", r2.messages[0].recipient.c_str());
  TEST_ASSERT_TRUE(r2.missing_recipient.empty());
}

// Channel down: the fault waits for the path and goes once it is up.
void test_path_down()
{
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, false, true);
  const StepResult r2 = PolicyA::step({ link_a() }, s_settings, r1.state, kT0 + kMinute, false, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "path", "null") + "]").c_str(),
                           queue_json(r2.queue).c_str());
  const StepResult r3 = PolicyA::step({ link_a() }, s_settings, r2.state, kT0 + 2 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r3.messages.size());
}

// A held waiting fault stays queued as held; a silenced one is never sent.
void test_held_and_silenced()
{
  Fault held = link_a();
  const StepResult r1 = PolicyA::step({ held }, s_settings, {}, kT0, true, true);
  held.held = true;
  const StepResult r2 = PolicyA::step({ held }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "held", "null") + "]").c_str(),
                           queue_json(r2.queue).c_str());
  Fault quiet = fault("LINK_DOWN", "b", kT0);
  quiet.silenced = true;
  const StepResult r3 = PolicyA::step({ quiet }, s_settings, {}, kT0, true, true);
  const StepResult r4 = PolicyA::step({ quiet }, s_settings, r3.state, kT0 + kMinute, true, true);
  TEST_ASSERT_TRUE(r4.messages.empty());
  TEST_ASSERT_TRUE(r4.state.pending.empty());
}

// While the diagnostics are not settled a notified fault missing from the list keeps its record and owes nothing yet.
void test_not_settled_keeps_record()
{
  Message first;
  const State s1 = after_first_a(first);
  const StepResult r = PolicyA::step({}, s_settings, s1, kT0 + 2 * kMinute, true, false);
  TEST_ASSERT_TRUE(r.messages.empty());
  TEST_ASSERT_FALSE(r.state.notified.at("LINK_DOWN|a").cleared_ms.has_value());
  TEST_ASSERT_FALSE(r.state.recovery_gather[0].has_value());
}

// Recovery on (A): one recovery message after its gather window, reporting the time the fault was seen gone.
void test_recovery_on()
{
  Message first;
  const State s1 = after_first_a(first);
  const StepResult r1 = PolicyA::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  TEST_ASSERT_TRUE(r1.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "gather", num(kT0 + 6 * kMinute), true) + "]")
                               .c_str(),
                           queue_json(r1.queue).c_str());
  const StepResult r2 = PolicyA::step({}, s_settings, r1.state, kT0 + 6 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_TRUE(r2.messages[0].recovery);
  TEST_ASSERT_EQUAL_STRING("Fixture NAPRAWIONE 1: 10:05 brak polaczenia [a]", r2.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_INT64(2, r2.state.counts[0]);
  const StepResult r3 = PolicyA::step({}, s_settings, r2.state, kT0 + 7 * kMinute, true, true);
  TEST_ASSERT_TRUE(r3.messages.empty());
}

// Recovery messages wait for the cap like alerts.
void test_recovery_under_cap()
{
  s_settings.severities[rank(Severity::Critical)].daily_cap = 1;
  Message first;
  const State s1 = after_first_a(first);
  TEST_ASSERT_TRUE(first.cap_reached);
  const StepResult r1 = PolicyA::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  const StepResult r2 = PolicyA::step({}, s_settings, r1.state, kT0 + 6 * kMinute, true, true);
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_EQUAL_STRING(("[" + entry("LINK_DOWN", "a", "critical", "cap", "null", true) + "]").c_str(),
                           queue_json(r2.queue).c_str());
}

// Recovery off (B): a cleared fault never gets a recovery message.
void test_recovery_off()
{
  s_settings = settings_with(kConfigB, "ops");
  Message first;
  const State s1 = after_first_b(first);
  const StepResult r1 = PolicyB::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  const StepResult r2 = PolicyB::step({}, s_settings, r1.state, kT0 + 6 * kMinute, true, true);
  const StepResult r3 = PolicyB::step({}, s_settings, r2.state, kT0 + kHour, true, true);
  TEST_ASSERT_TRUE(r1.messages.empty());
  TEST_ASSERT_TRUE(r2.messages.empty());
  TEST_ASSERT_TRUE(r3.messages.empty());
  TEST_ASSERT_EQUAL_STRING("[]", queue_json(r3.queue).c_str());
}

// Refund of a first message: counters back, the record gone, the next step queues the fault again.
void test_refund_first_message()
{
  Message first;
  const State s1 = after_first_a(first);
  const State back = PolicyA::refund(s1, first);
  TEST_ASSERT_EQUAL_INT64(0, back.counts[0]);
  TEST_ASSERT_EQUAL_INT64(0, back.total);
  TEST_ASSERT_TRUE(back.notified.empty());
  const StepResult r = PolicyA::step({ link_a() }, s_settings, back, kT0 + 61 * kSecond, true, true);
  TEST_ASSERT_EQUAL_STRING(
      ("[" + entry("LINK_DOWN", "a", "critical", "gather", num(kT0 + 121 * kSecond)) + "]").c_str(),
      queue_json(r.queue).c_str());
}

// Refund of a repeat restores the record it replaced.
void test_refund_repeat_restores_previous()
{
  s_settings = settings_with(kConfigB, "ops");
  Message first;
  const State s1 = after_first_b(first);
  const int64_t due = kT0 + kMinute + 2 * kHour;
  const StepResult r1 = PolicyB::step({ link_a() }, s_settings, s1, due, true, true);
  const StepResult r2 = PolicyB::step({ link_a() }, s_settings, r1.state, due + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  TEST_ASSERT_TRUE(r2.messages[0].faults[0].previous.has_value());
  const State back = PolicyB::refund(r2.state, r2.messages[0]);
  TEST_ASSERT_EQUAL_INT64(kT0 + kMinute, back.notified.at("LINK_DOWN|a").sent_ms);
  TEST_ASSERT_EQUAL_INT64(1, back.counts[0]);
}

// Refund of a recovery message makes the recovery owed again.
void test_refund_recovery()
{
  Message first;
  const State s1 = after_first_a(first);
  const StepResult r1 = PolicyA::step({}, s_settings, s1, kT0 + 5 * kMinute, true, true);
  const StepResult r2 = PolicyA::step({}, s_settings, r1.state, kT0 + 6 * kMinute, true, true);
  const State back = PolicyA::refund(r2.state, r2.messages[0]);
  TEST_ASSERT_EQUAL_INT64(0, back.notified.at("LINK_DOWN|a").recovered_ms);
  TEST_ASSERT_EQUAL_INT64(1, back.counts[0]);
}

// Test message: ignores windows, counts on the global cap, goes to the recipient setting in its compared form.
void test_test_message()
{
  const int64_t night = utc_ms(2026, 6, 10, 1, 0); // 03:00 local, outside error and warning hours
  s_settings.recipient = "  OPS ";
  const TestResult ok = PolicyA::test(s_settings, {}, night);
  TEST_ASSERT_TRUE(ok.message.has_value());
  TEST_ASSERT_TRUE(ok.message->test);
  TEST_ASSERT_EQUAL_STRING("Test Fixture: powiadomienia dzialaja, 03:00", ok.message->text.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", ok.message->recipient.c_str());
  TEST_ASSERT_EQUAL_INT64(1, ok.state.total);
  TEST_ASSERT_EQUAL_INT64(0, ok.state.counts[0]);
}

// Test message refusals: a bad or (A, required) missing recipient, the global cap; B sends without one.
void test_test_message_refused()
{
  s_settings.recipient = "a b";
  const TestResult bad = PolicyA::test(s_settings, {}, kT0);
  TEST_ASSERT_EQUAL(TestRefusal::Recipient, bad.refusal);
  TEST_ASSERT_FALSE(bad.message.has_value());
  TEST_ASSERT_EQUAL_INT64(0, bad.state.total);
  s_settings.recipient = "";
  TEST_ASSERT_EQUAL(TestRefusal::Recipient, PolicyA::test(s_settings, {}, kT0).refusal);
  const TestResult optional = PolicyB::test(s_settings, {}, kT0);
  TEST_ASSERT_TRUE(optional.message.has_value());
  TEST_ASSERT_EQUAL_STRING("", optional.message->recipient.c_str());
  s_settings.recipient = "ops";
  State full;
  full.day = "2026-06-10";
  full.total = 15;
  TEST_ASSERT_EQUAL(TestRefusal::Cap, PolicyA::test(s_settings, full, kT0).refusal);
  TEST_ASSERT_TRUE(PolicyB::test(s_settings, {}, kT0).message.has_value());
  s_settings.recipient = "A B";
  TEST_ASSERT_EQUAL(TestRefusal::Recipient, PolicyB::test(s_settings, {}, kT0).refusal);
}

// Restart: state to JSON and back; the next step neither repeats a sent message nor loses a waiting one.
void test_restore_after_restart()
{
  const int64_t seen = kT0 + kMinute + 30 * kSecond; // after the critical message: no piggyback
  const Fault s = fault("SENSOR_SLOW", "s", seen);
  const StepResult r1 = PolicyA::step({ link_a() }, s_settings, {}, kT0, true, true);
  const StepResult r2 = PolicyA::step({ link_a() }, s_settings, r1.state, kT0 + kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r2.messages.size());
  const StepResult r3 = PolicyA::step({ link_a(), s }, s_settings, r2.state, seen, true, true);
  JsonDocument doc;
  state_to_json(r3.state, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  JsonDocument read;
  TEST_ASSERT_FALSE(deserializeJson(read, text));
  const State restored = state_from_json(read.as<JsonVariantConst>());
  TEST_ASSERT_EQUAL_STRING(text.c_str(), state_json(restored).c_str());
  const StepResult r4 = PolicyA::step({ link_a(), s }, s_settings, restored, kT0 + 2 * kMinute, true, true);
  TEST_ASSERT_TRUE(r4.messages.empty());
  const std::string expected =
      "[" + entry("LINK_DOWN", "a", "critical", "repeat", num(kT0 + kMinute + 2 * kHour)) + "," +
      entry("SENSOR_SLOW", "s", "warning", "gather", num(seen + 15 * kMinute)) + "]";
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), queue_json(r4.queue).c_str());
  const StepResult r5 =
      PolicyA::step({ link_a(), s }, s_settings, r4.state, seen + 15 * kMinute, true, true);
  TEST_ASSERT_EQUAL_size_t(1, r5.messages.size());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: 10:01 czujnik wolny [s]", r5.messages[0].text.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", r5.messages[0].recipient.c_str());
}

// The state JSON has the fixed keys and forms.
void test_state_json_form()
{
  State state;
  state.day = "2026-06-10";
  state.counts = { 1, 0, 2 };
  state.total = 3;
  state.notified["A|x"] = { 5, 4, std::nullopt, 0 };
  state.pending["B|"] = { "B", "", Severity::Warning, 7, 8 };
  state.gather[0] = 9;
  TEST_ASSERT_EQUAL_STRING(
      "{\"day\":\"2026-06-10\",\"counts\":{\"critical\":1,\"error\":0,\"warning\":2,\"total\":3},"
      "\"notified\":{\"A|x\":{\"sentMs\":5,\"firstSeenMs\":4,\"clearedMs\":null,\"recoveredMs\":0}},"
      "\"pending\":{\"B|\":{\"code\":\"B\",\"source\":\"\",\"severity\":\"warning\",\"firstSeenMs\":7,\"sinceMs\":8}},"
      "\"gather\":{\"critical\":9,\"error\":null,\"warning\":null},"
      "\"recoveryGather\":{\"critical\":null,\"error\":null,\"warning\":null}}",
      state_json(state).c_str());
}

// A damaged state JSON keeps its valid parts.
void test_damaged_state_keeps_valid_parts()
{
  JsonDocument doc;
  deserializeJson(doc, "{\"day\":5,\"counts\":{\"critical\":\"x\",\"error\":2,\"total\":true},"
                       "\"notified\":{\"nokey\":{\"sentMs\":1},\"A|x\":{\"sentMs\":3},\"B|y\":{\"sentMs\":\"z\"}},"
                       "\"pending\":{\"C|z\":{\"code\":\"C\",\"source\":\"z\",\"severity\":\"error\","
                       "\"firstSeenMs\":1,\"sinceMs\":2},"
                       "\"D|w\":{\"code\":\"D\",\"source\":\"q\",\"severity\":\"error\"},"
                       "\"E|\":{\"code\":\"E\",\"source\":\"\",\"severity\":\"info\"}},\"gather\":{\"error\":4}}");
  const State state = state_from_json(doc.as<JsonVariantConst>());
  TEST_ASSERT_EQUAL_STRING(
      "{\"day\":\"\",\"counts\":{\"critical\":0,\"error\":2,\"warning\":0,\"total\":0},"
      "\"notified\":{\"A|x\":{\"sentMs\":3,\"firstSeenMs\":0,\"clearedMs\":null,\"recoveredMs\":3}},"
      "\"pending\":{\"C|z\":{\"code\":\"C\",\"source\":\"z\",\"severity\":\"error\",\"firstSeenMs\":1,\"sinceMs\":2}},"
      "\"gather\":{\"critical\":null,\"error\":4,\"warning\":null},"
      "\"recoveryGather\":{\"critical\":null,\"error\":null,\"warning\":null}}",
      state_json(state).c_str());
  JsonDocument array;
  deserializeJson(array, "[1]");
  TEST_ASSERT_TRUE(state_from_json(array.as<JsonVariantConst>()).notified.empty());
}

// Message JSON: fixed form with `previous` on alert faults, read back for a refund; malformed ones refused.
void test_message_json_round_trip()
{
  Message first;
  const State s1 = after_first_a(first);
  const std::string expected = "{\"severity\":\"critical\",\"recovery\":false,\"recipient\":\"ops\","
                               "\"text\":\"Fixture KRYT 1: 10:00 brak polaczenia [a]\",\"faults\":[{\"code\":"
                               "\"LINK_DOWN\",\"source\":\"a\",\"severity\":\"critical\",\"firstSeenMs\":" +
                               num(kT0) + ",\"sinceMs\":" + num(kT0) +
                               ",\"text\":\"brak połączenia\",\"previous\":null}],\"capReached\":false,\"sentMs\":" +
                               num(kT0 + kMinute) + ",\"day\":\"2026-06-10\"}";
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), message_json(first).c_str());
  JsonDocument doc;
  deserializeJson(doc, expected);
  Message read;
  TEST_ASSERT_TRUE(message_from_json(doc.as<JsonVariantConst>(), read));
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), message_json(read).c_str());
  TEST_ASSERT_TRUE(PolicyA::refund(s1, read).notified.empty());
  JsonDocument bad;
  deserializeJson(bad, "{\"severity\":\"bogus\",\"recipient\":\"\",\"text\":\"\",\"day\":\"\",\"faults\":[]}");
  TEST_ASSERT_FALSE(message_from_json(bad.as<JsonVariantConst>(), read));
  deserializeJson(bad, "{\"severity\":\"test\",\"recipient\":\"\",\"text\":\"\",\"day\":\"\"}");
  TEST_ASSERT_FALSE(message_from_json(bad.as<JsonVariantConst>(), read));
  deserializeJson(bad, "{\"severity\":\"test\",\"recipient\":\"\",\"text\":\"t\",\"day\":\"d\",\"faults\":[]}");
  TEST_ASSERT_TRUE(message_from_json(bad.as<JsonVariantConst>(), read));
  TEST_ASSERT_EQUAL_STRING("test", message_severity_name(read));
}

// Fault list JSON without `previous` (the log form); entries without severity or texts are skipped.
void test_faults_json_log_form()
{
  JsonDocument doc;
  deserializeJson(doc, "[{\"code\":\"A\",\"source\":\"\",\"severity\":\"error\",\"firstSeenMs\":5,\"text\":\"t\"},"
                       "{\"code\":\"B\"}]");
  const std::vector<MsgFault> faults = faults_from_json(doc.as<JsonArrayConst>());
  TEST_ASSERT_EQUAL_size_t(1, faults.size());
  TEST_ASSERT_EQUAL_INT64(5, faults[0].since_ms);
  JsonDocument out;
  faults_to_json(faults, out.to<JsonArray>());
  std::string text;
  serializeJson(out, text);
  TEST_ASSERT_EQUAL_STRING(
      "[{\"code\":\"A\",\"source\":\"\",\"severity\":\"error\",\"firstSeenMs\":5,\"sinceMs\":5,\"text\":\"t\"}]",
      text.c_str());
}

// Reason names.
void test_reason_names()
{
  TEST_ASSERT_EQUAL_STRING("gather", reason_name(Reason::Gather));
  TEST_ASSERT_EQUAL_STRING("hours", reason_name(Reason::Hours));
  TEST_ASSERT_EQUAL_STRING("repeat", reason_name(Reason::Repeat));
  TEST_ASSERT_EQUAL_STRING("cap", reason_name(Reason::Cap));
  TEST_ASSERT_EQUAL_STRING("recipient", reason_name(Reason::Recipient));
  TEST_ASSERT_EQUAL_STRING("path", reason_name(Reason::Path));
  TEST_ASSERT_EQUAL_STRING("held", reason_name(Reason::Held));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_no_faults_no_message);
  RUN_TEST(test_cleared_within_gather);
  RUN_TEST(test_several_faults_one_message);
  RUN_TEST(test_window_one_waits_for_hours);
  RUN_TEST(test_window_count_above_config);
  RUN_TEST(test_window_count_zero);
  RUN_TEST(test_windows_four);
  RUN_TEST(test_window_over_midnight);
  RUN_TEST(test_window_dst_spring);
  RUN_TEST(test_window_dst_autumn);
  RUN_TEST(test_repeat_interval_and_flapping);
  RUN_TEST(test_repeat_never_once_per_occurrence);
  RUN_TEST(test_severity_cap_and_day_roll);
  RUN_TEST(test_day_roll_across_dst);
  RUN_TEST(test_global_cap);
  RUN_TEST(test_piggyback);
  RUN_TEST(test_piggyback_every_lower);
  RUN_TEST(test_disabled_code_and_changed_severity);
  RUN_TEST(test_default_disabled_code);
  RUN_TEST(test_severity_disabled);
  RUN_TEST(test_master_switch_off);
  RUN_TEST(test_not_configured_recipient_required);
  RUN_TEST(test_not_configured_recipient_optional);
  RUN_TEST(test_path_down);
  RUN_TEST(test_held_and_silenced);
  RUN_TEST(test_not_settled_keeps_record);
  RUN_TEST(test_recovery_on);
  RUN_TEST(test_repeat_never_reraised_open_fault_is_same_occurrence);
  RUN_TEST(test_repeat_never_after_recovery_is_new_occurrence);
  RUN_TEST(test_recovery_under_cap);
  RUN_TEST(test_recovery_off);
  RUN_TEST(test_refund_first_message);
  RUN_TEST(test_refund_repeat_restores_previous);
  RUN_TEST(test_refund_recovery);
  RUN_TEST(test_test_message);
  RUN_TEST(test_test_message_refused);
  RUN_TEST(test_restore_after_restart);
  RUN_TEST(test_state_json_form);
  RUN_TEST(test_damaged_state_keeps_valid_parts);
  RUN_TEST(test_message_json_round_trip);
  RUN_TEST(test_faults_json_log_form);
  RUN_TEST(test_reason_names);
  return UNITY_END();
}
