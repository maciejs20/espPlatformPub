// Tests of lib/notify/notify_policy notify_text: folding, GSM septets, segment budget, alert text with the "more" tail,
// cap marker and recovery tag, test text, never split.
// Run: pio test -e native -f native/notify/test_notify_text
#include <unity.h>

#include <string>
#include <vector>

#include "notify_fixture.h"
#include "notify_text.h"

using namespace fixture;

namespace
{

// One item at 07:00 with `text` and no source.
TextItem item(const std::string &text)
{
  return { "07:00", text, "" };
}

} // namespace

// Nothing to reset.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// Polish letters lose their marks, other code points become `?`, an invalid byte is one `?`, a backtick an apostrophe.
void test_fold_text()
{
  TEST_ASSERT_EQUAL_STRING("zazolc gesla jazn ZAZOLC", fold_text("zażółć gęślą jaźń ŻAŹÓŁĆ").c_str());
  TEST_ASSERT_EQUAL_STRING("cena 5?", fold_text("cena 5€").c_str());
  TEST_ASSERT_EQUAL_STRING("a?b", fold_text("a\xff" "b").c_str());
  TEST_ASSERT_EQUAL_STRING("a?", fold_text("a\xc5").c_str());
  TEST_ASSERT_EQUAL_STRING("it's", fold_text("it`s").c_str());
  TEST_ASSERT_EQUAL_STRING("", fold_text("").c_str());
}

// Extension characters count two septets.
void test_septets()
{
  TEST_ASSERT_EQUAL_size_t(3, septets("abc"));
  TEST_ASSERT_EQUAL_size_t(6, septets("a[b]"));
  TEST_ASSERT_EQUAL_size_t(16, septets("^{}\\[]~|"));
  TEST_ASSERT_EQUAL_size_t(0, septets(""));
}

// 160 septets for one segment, 153 each for more.
void test_budget()
{
  TEST_ASSERT_EQUAL_size_t(160, budget(1));
  TEST_ASSERT_EQUAL_size_t(306, budget(2));
  TEST_ASSERT_EQUAL_size_t(765, budget(5));
  TEST_ASSERT_EQUAL_size_t(160, budget(0));
}

// The alert text lists the faults in order with time and source, folded.
void test_compose_alert_list()
{
  const std::vector<TextItem> items = { { "07:12", "brak połączenia", "pompa1" }, { "07:13", "brak MQTT", "" } };
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 2: 07:12 brak polaczenia [pompa1]; 07:13 brak MQTT",
                           compose_alert("Fixture", Severity::Critical, items, 1, false, false, kTexts).c_str());
}

// One segment: 159 and 160 septets fit, 161 replaces the item with the "more" tail.
void test_compose_alert_single_budget()
{
  // "Fixture UWAGA 1: 07:00 " = 23 characters.
  const std::string below(136, 'x');
  const std::string at(137, 'x');
  const std::string above(138, 'x');
  TEST_ASSERT_EQUAL_STRING(("Fixture UWAGA 1: 07:00 " + below).c_str(),
                           compose_alert("Fixture", Severity::Warning, { item(below) }, 1, false, false, kTexts)
                               .c_str());
  TEST_ASSERT_EQUAL_STRING(("Fixture UWAGA 1: 07:00 " + at).c_str(),
                           compose_alert("Fixture", Severity::Warning, { item(at) }, 1, false, false, kTexts).c_str());
  TEST_ASSERT_EQUAL_STRING("Fixture UWAGA 1: +1 innych",
                           compose_alert("Fixture", Severity::Warning, { item(above) }, 1, false, false, kTexts)
                               .c_str());
}

// Two segments: 306 septets fit, 307 do not.
void test_compose_alert_multi_budget()
{
  // "Fixture BLAD 1: 07:00 " = 22 characters.
  const std::string at(284, 'x');
  const std::string above(285, 'x');
  TEST_ASSERT_EQUAL_STRING(("Fixture BLAD 1: 07:00 " + at).c_str(),
                           compose_alert("Fixture", Severity::Error, { item(at) }, 2, false, false, kTexts).c_str());
  TEST_ASSERT_EQUAL_STRING("Fixture BLAD 1: +1 innych",
                           compose_alert("Fixture", Severity::Error, { item(above) }, 2, false, false, kTexts).c_str());
}

// The tail names the number of items left out (`<k>`), exactly at the budget.
void test_compose_alert_more_tail()
{
  const std::string text(60, 'x');
  const std::string part = "07:00 " + text;
  // 15 + 1 + 66 + 2 + 66 + 10 = 160.
  TEST_ASSERT_EQUAL_STRING(("Fixture BLAD 3: " + part + "; " + part + " +1 innych").c_str(),
                           compose_alert("Fixture", Severity::Error, { item(text), item(text), item(text) }, 1, false,
                                         false, kTexts)
                               .c_str());
}

// The cap marker ends the text; it counts against the budget.
void test_compose_alert_cap_marker()
{
  TEST_ASSERT_EQUAL_STRING("Fixture KRYT 1: 07:00 a (limit dzienny)",
                           compose_alert("Fixture", Severity::Critical, { item("a") }, 1, true, false, kTexts).c_str());
}

// A recovery message has the recovery tag instead of the severity's.
void test_compose_alert_recovery_tag()
{
  TEST_ASSERT_EQUAL_STRING("Fixture NAPRAWIONE 1: 07:00 a",
                           compose_alert("Fixture", Severity::Critical, { item("a") }, 1, false, true, kTexts).c_str());
}

// A name longer than the budget is cut at the budget, never split into a second message.
void test_compose_alert_never_split()
{
  const std::string name(170, 'n');
  const std::string text = compose_alert(name, Severity::Warning, { item("a") }, 1, false, false, kTexts);
  TEST_ASSERT_EQUAL_STRING(std::string(160, 'n').c_str(), text.c_str());
}

// The test text replaces `<Name>` and `<HH:MM>` and is folded.
void test_compose_test()
{
  TEST_ASSERT_EQUAL_STRING("Test Fixture: powiadomienia dzialaja, 07:05",
                           compose_test("Fixture", "07:05", kTexts).c_str());
  TEST_ASSERT_EQUAL_STRING("Test Zolw: powiadomienia dzialaja, 23:59",
                           compose_test("Żółw", "23:59", kTexts).c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fold_text);
  RUN_TEST(test_septets);
  RUN_TEST(test_budget);
  RUN_TEST(test_compose_alert_list);
  RUN_TEST(test_compose_alert_single_budget);
  RUN_TEST(test_compose_alert_multi_budget);
  RUN_TEST(test_compose_alert_more_tail);
  RUN_TEST(test_compose_alert_cap_marker);
  RUN_TEST(test_compose_alert_recovery_tag);
  RUN_TEST(test_compose_alert_never_split);
  RUN_TEST(test_compose_test);
  return UNITY_END();
}
