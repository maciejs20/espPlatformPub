// Tests of lib/notify/notify_policy configuration, catalogue and settings values: valid() cases, defaults() against
// the operator table, window and recipient parsing, catalogue lookup.
// Run: pio test -e native -f native/notify/test_notify_config
#include <unity.h>

#include <array>
#include <string>

#include "notify_fixture.h"
#include "notify_settings.h"

using namespace fixture;

namespace
{

// Catalogues and texts of the invalid configurations.
constexpr std::array<CatalogEntry, 2> kDuplicate = { { { "A", Severity::Error, "a", "x", true, true },
                                                       { "A", Severity::Warning, "b", "x", true, true } } };
constexpr std::array<CatalogEntry, 1> kLongText = { {
    { "A", Severity::Error, "12345678901234567890123456789012345678901", "x", true, true } } };
constexpr std::array<CatalogEntry, 1> kFortyPolish = { {
    { "A", Severity::Error, "ąęćłńóśźżąęćłńóśźżąęćłńóśźżąęćłńóśźżąęćł", "x", true, true } } };
constexpr Texts kEmptyTag = { { "KRYT", "", "UWAGA" }, " +<k>", " (l)", "OK", "Test <Name> <HH:MM>" };

constexpr Config kWindows0 = { kCatalogue, kTexts, 0, true, true, false, 1, "n", "p" };
constexpr Config kWindows4 = { kCatalogue, kTexts, 4, true, true, false, 1, "n", "p" };
constexpr Config kWindows5 = { kCatalogue, kTexts, 5, true, true, false, 1, "n", "p" };
constexpr Config kNoCatalogue = { {}, kTexts, 1, true, true, false, 1, "n", "p" };
constexpr Config kDuplicateCodes = { kDuplicate, kTexts, 1, true, true, false, 1, "n", "p" };
constexpr Config kTextTooLong = { kLongText, kTexts, 1, true, true, false, 1, "n", "p" };
constexpr Config kPolish40 = { kFortyPolish, kTexts, 1, true, true, false, 1, "n", "p" };
constexpr Config kNoLog = { kCatalogue, kTexts, 1, true, true, false, 0, "n", "p" };
constexpr Config kNoTag = { kCatalogue, kEmptyTag, 1, true, true, false, 1, "n", "p" };
// Transport fields at and beyond their bounds (faults 1..20, outbox 1..16, slug 1..20 a-z 0-9).
constexpr Config kEdges = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::ZteOrder,
                            "abcdefghij0123456789", 1, 1 };
constexpr Config kMaxes = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 20, 16 };
constexpr Config kFaults0 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 0, 1 };
constexpr Config kFaults21 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 21, 1 };
constexpr Config kOutbox0 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 0 };
constexpr Config kOutbox17 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 17 };
constexpr Config kSlugEmpty = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "", 1, 1 };
constexpr Config kSlugLong = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic,
                               "abcdefghij0123456789x", 1, 1 };
constexpr Config kSlugUpper = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "Ab", 1, 1 };
constexpr Config kSlugDash = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a-b", 1, 1 };

// Asserts one severity's defaults.
void check_severity(const SeveritySettings &s, uint16_t start, uint16_t end, uint32_t gather, uint32_t repeat,
                    uint16_t cap)
{
  TEST_ASSERT_TRUE(s.enabled);
  TEST_ASSERT_EQUAL_UINT8(1, s.window_count);
  TEST_ASSERT_EQUAL_UINT16(start, s.windows[0].start);
  TEST_ASSERT_EQUAL_UINT16(end, s.windows[0].end);
  TEST_ASSERT_EQUAL_UINT32(gather, s.gather_s);
  TEST_ASSERT_EQUAL_UINT32(repeat, s.repeat_s);
  TEST_ASSERT_EQUAL_UINT16(cap, s.daily_cap);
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

// The fixture configurations and the limits 4 windows and 40 characters (code points) are valid.
void test_valid_true()
{
  constexpr bool kA = valid(kConfigA);
  constexpr bool kB = valid(kConfigB);
  constexpr bool k4 = valid(kWindows4);
  constexpr bool k40 = valid(kPolish40);
  TEST_ASSERT_TRUE(kA);
  TEST_ASSERT_TRUE(kB);
  TEST_ASSERT_TRUE(k4);
  TEST_ASSERT_TRUE(k40);
}

// Windows 0 or 5, an empty catalogue, duplicate codes, a 41-character text, no log entry or an empty tag are invalid.
void test_valid_false()
{
  constexpr bool k0 = valid(kWindows0);
  constexpr bool k5 = valid(kWindows5);
  constexpr bool kEmpty = valid(kNoCatalogue);
  constexpr bool kDup = valid(kDuplicateCodes);
  constexpr bool kLong = valid(kTextTooLong);
  constexpr bool kLog = valid(kNoLog);
  constexpr bool kTag = valid(kNoTag);
  TEST_ASSERT_FALSE(k0);
  TEST_ASSERT_FALSE(k5);
  TEST_ASSERT_FALSE(kEmpty);
  TEST_ASSERT_FALSE(kDup);
  TEST_ASSERT_FALSE(kLong);
  TEST_ASSERT_FALSE(kLog);
  TEST_ASSERT_FALSE(kTag);
}

// Owner pass at and beyond its bounds (1..kOwnerPassMaxMs).
constexpr Config kPass0 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 1, 0 };
constexpr Config kPass1 = { kCatalogue, kTexts, 1, true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 1, 1 };
constexpr Config kPassMax = { kCatalogue, kTexts, 1,   true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 1,
                              kOwnerPassMaxMs };
constexpr Config kPassOver = { kCatalogue, kTexts, 1,   true, true, false, 1, "n", "p", Contract::Generic, "a", 1, 1,
                               static_cast<uint16_t>(kOwnerPassMaxMs + 1) };

// The owner pass: default 100 ms, valid from 1 to kOwnerPassMaxMs, refused at 0 and above.
void test_valid_owner_pass()
{
  TEST_ASSERT_EQUAL_UINT16(100, kConfigA.owner_pass_ms);
  constexpr std::array<bool, 4> kValid = { valid(kPass0), valid(kPass1), valid(kPassMax), valid(kPassOver) };
  TEST_ASSERT_FALSE(kValid[0]);
  TEST_ASSERT_TRUE(kValid[1]);
  TEST_ASSERT_TRUE(kValid[2]);
  TEST_ASSERT_FALSE(kValid[3]);
}

// The transport fields: defaults, accepted bounds and every refused value.
void test_valid_transport_fields()
{
  TEST_ASSERT_TRUE(kConfigA.contract == Contract::Generic);
  TEST_ASSERT_EQUAL_STRING("notify", std::string(kConfigA.ref_slug).c_str());
  TEST_ASSERT_EQUAL_UINT8(20, kConfigA.faults_max);
  TEST_ASSERT_EQUAL_UINT8(16, kConfigA.outbox);
  constexpr bool kOkEdges = valid(kEdges);
  constexpr bool kOkMaxes = valid(kMaxes);
  TEST_ASSERT_TRUE(kOkEdges);
  TEST_ASSERT_TRUE(kOkMaxes);
  constexpr std::array<bool, 8> kRefused = { valid(kFaults0),    valid(kFaults21),  valid(kOutbox0),
                                             valid(kOutbox17),   valid(kSlugEmpty), valid(kSlugLong),
                                             valid(kSlugUpper),  valid(kSlugDash) };
  for (const bool ok : kRefused)
  {
    TEST_ASSERT_FALSE(ok);
  }
}

// Settings::await_answer is off by default.
void test_await_answer_default()
{
  TEST_ASSERT_FALSE(defaults(kConfigA).await_answer);
}

// defaults() equals the operator table of 2026-11-09 and takes name and prefix from the configuration.
void test_defaults_operator_table()
{
  const Settings s = defaults(kConfigA);
  TEST_ASSERT_TRUE(s.enabled);
  TEST_ASSERT_EQUAL_STRING("Fixture", s.name.c_str());
  TEST_ASSERT_EQUAL_STRING("fixture", s.prefix.c_str());
  TEST_ASSERT_EQUAL_UINT16(15, s.daily_cap);
  TEST_ASSERT_EQUAL_UINT8(1, s.segments);
  TEST_ASSERT_TRUE(s.codes.empty());
  TEST_ASSERT_EQUAL_STRING("", s.recipient.c_str());
  check_severity(s.severities[rank(Severity::Critical)], 0, 1440, 60, 7200, 10);
  check_severity(s.severities[rank(Severity::Error)], 420, 1320, 300, 28800, 5);
  check_severity(s.severities[rank(Severity::Warning)], 480, 1200, 900, 0, 3);
}

// Window texts parse with hyphen or en dash and spaces; 24:00 only as end; equal ends and bad digits are refused.
void test_parse_window()
{
  Window w;
  TEST_ASSERT_TRUE(parse_window("07:00-22:00", w));
  TEST_ASSERT_EQUAL_UINT16(420, w.start);
  TEST_ASSERT_EQUAL_UINT16(1320, w.end);
  TEST_ASSERT_TRUE(parse_window("  22:00 \xe2\x80\x93 06:00 ", w));
  TEST_ASSERT_EQUAL_UINT16(1320, w.start);
  TEST_ASSERT_EQUAL_UINT16(360, w.end);
  TEST_ASSERT_TRUE(parse_window("00:00-24:00", w));
  TEST_ASSERT_EQUAL_UINT16(1440, w.end);
  w = { 1, 2 };
  TEST_ASSERT_FALSE(parse_window("24:00-01:00", w));
  TEST_ASSERT_FALSE(parse_window("07:60-08:00", w));
  TEST_ASSERT_FALSE(parse_window("07:00-07:00", w));
  TEST_ASSERT_FALSE(parse_window("", w));
  TEST_ASSERT_FALSE(parse_window("7:00-8:00", w));
  TEST_ASSERT_FALSE(parse_window("07:00", w));
  TEST_ASSERT_FALSE(parse_window("07:00+08:00", w));
  TEST_ASSERT_FALSE(parse_window("07:00-08:00x", w));
  TEST_ASSERT_EQUAL_UINT16(1, w.start);
}

// Window text is HH:MM-HH:MM.
void test_window_text()
{
  TEST_ASSERT_EQUAL_STRING("00:00-24:00", window_text({ 0, 1440 }).c_str());
  TEST_ASSERT_EQUAL_STRING("22:05-06:30", window_text({ 1325, 390 }).c_str());
}

// Recipient ids: 1-32 of a-z 0-9 _ -; the compared form is trimmed and lower case (Kelvin sign as k).
void test_recipient()
{
  TEST_ASSERT_TRUE(is_recipient("ops_1-a"));
  TEST_ASSERT_TRUE(is_recipient(std::string(32, 'a')));
  TEST_ASSERT_FALSE(is_recipient(std::string(33, 'a')));
  TEST_ASSERT_FALSE(is_recipient(""));
  TEST_ASSERT_FALSE(is_recipient("Ops"));
  TEST_ASSERT_FALSE(is_recipient("a b"));
  TEST_ASSERT_EQUAL_STRING("ops", recipient_form("  OPS ").c_str());
  TEST_ASSERT_EQUAL_STRING("kk", recipient_form("\xe2\x84\xaaK").c_str());
  TEST_ASSERT_EQUAL_STRING("\xc5\xbc", recipient_form("\xc5\xbc").c_str());
}

// Catalogue lookup, selection and severity names.
void test_catalogue()
{
  TEST_ASSERT_NOT_NULL(find(kCatalogue, "LINK_DOWN"));
  TEST_ASSERT_NULL(find(kCatalogue, "NOPE"));
  TEST_ASSERT_TRUE(is_selectable(kCatalogue, "LINK_DOWN"));
  TEST_ASSERT_FALSE(is_selectable(kCatalogue, "HIDDEN"));
  TEST_ASSERT_FALSE(is_selectable(kCatalogue, "INFO_EVENT"));
  TEST_ASSERT_FALSE(is_selectable(kCatalogue, "NOPE"));
  TEST_ASSERT_EQUAL_STRING("never", severity_name(Severity::Never));
  Severity s = Severity::Never;
  TEST_ASSERT_TRUE(parse_severity("error", s));
  TEST_ASSERT_EQUAL(Severity::Error, s);
  TEST_ASSERT_FALSE(parse_severity("never", s));
  TEST_ASSERT_EQUAL(Severity::Error, s);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_valid_true);
  RUN_TEST(test_valid_false);
  RUN_TEST(test_valid_transport_fields);
  RUN_TEST(test_valid_owner_pass);
  RUN_TEST(test_await_answer_default);
  RUN_TEST(test_defaults_operator_table);
  RUN_TEST(test_parse_window);
  RUN_TEST(test_window_text);
  RUN_TEST(test_recipient);
  RUN_TEST(test_catalogue);
  return UNITY_END();
}
