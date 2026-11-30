// Tests of lib/net/net_ap_channel: weight, score, pick, deadline and log lines of the configuration AP channel choice.
// Run: pio test -e native -f native/net/test_net_ap_channel
// Formula: w = clamp(rssi + 100, 1, 70); score[c] += w * (5 - |ch - c|) for |ch - c| <= 4; HT40 adds its secondary.

#include <unity.h>

#include <cstring>

#include "net_ap_channel.h"

using namespace ap_channel;

namespace
{

// Returns a survey with the records `list` of `n` entries added.
Survey survey(const Seen *list, size_t n)
{
  Survey s;
  for (size_t i = 0; i < n; ++i)
  {
    add(s, list[i]);
  }
  return s;
}

// Asserts the three scores of `s`.
void scores(const Survey &s, uint32_t a, uint32_t b, uint32_t c)
{
  TEST_ASSERT_EQUAL_UINT32(a, s.score[0]);
  TEST_ASSERT_EQUAL_UINT32(b, s.score[1]);
  TEST_ASSERT_EQUAL_UINT32(c, s.score[2]);
}

} // namespace

// Resets nothing: every test builds its own survey.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// Weight below, at and above both clamp limits.
void test_weight_boundaries()
{
  TEST_ASSERT_EQUAL_UINT32(1, weight(-101));
  TEST_ASSERT_EQUAL_UINT32(1, weight(-100));
  TEST_ASSERT_EQUAL_UINT32(1, weight(-99));
  TEST_ASSERT_EQUAL_UINT32(69, weight(-31));
  TEST_ASSERT_EQUAL_UINT32(70, weight(-30));
  TEST_ASSERT_EQUAL_UINT32(70, weight(-29));
  TEST_ASSERT_EQUAL_UINT32(70, weight(0));
  TEST_ASSERT_EQUAL_UINT32(70, weight(5));
}

// An empty scan ties all: the previous channel stays.
void test_empty_survey_keeps_previous()
{
  const Survey s;
  TEST_ASSERT_EQUAL_UINT8(11, pick(s, 11, 6));
  TEST_ASSERT_EQUAL_UINT16(0, s.networks);
}

// Previous not a candidate (3): the fallback 6.
void test_empty_survey_default_when_previous_not_candidate()
{
  const Survey s;
  TEST_ASSERT_EQUAL_UINT8(6, pick(s, 3, 6));
}

// -30 on 6: w 70, 6:350, 1 and 11 at 0 tie (neither previous nor fallback) -> lower 1.
void test_one_strong_ap_on_6_picks_1()
{
  const Seen l[] = {{6, 0, -30}};
  const Survey s = survey(l, 1);
  scores(s, 0, 350, 0);
  TEST_ASSERT_EQUAL_UINT8(1, pick(s, 6, 6));
}

// -60 on 1 and on 6: w 40 each, 1:200 6:200 11:0 -> 11.
void test_crowded_1_and_6_picks_11()
{
  const Seen l[] = {{1, 0, -60}, {6, 0, -60}};
  const Survey s = survey(l, 2);
  scores(s, 200, 200, 0);
  TEST_ASSERT_EQUAL_UINT8(11, pick(s, 1, 6));
}

// -50 on 3: w 50, 1: 50*3 = 150, 6: 50*2 = 100, 11: d 8 -> 0.
void test_overlap_from_3()
{
  const Seen l[] = {{3, 0, -50}};
  const Survey s = survey(l, 1);
  scores(s, 150, 100, 0);
  TEST_ASSERT_EQUAL_UINT8(11, pick(s, 6, 6));
}

// -50 on 9: 1: d 8 -> 0, 6: 50*2 = 100, 11: 50*3 = 150.
void test_overlap_from_9()
{
  const Seen l[] = {{9, 0, -50}};
  const Survey s = survey(l, 1);
  scores(s, 0, 100, 150);
  TEST_ASSERT_EQUAL_UINT8(1, pick(s, 6, 6));
}

// -50 on 6: 6: 50*5 = 250; 1 and 11 are 5 away -> 0.
void test_overlap_span_5_is_zero()
{
  const Seen l[] = {{6, 0, -50}};
  scores(survey(l, 1), 0, 250, 0);
}

// Primary 1 above at -50 (secondary 5): 1: 250 + 50 = 300, 6: 0 + 200 = 200, 11: 0.
void test_ht40_secondary_counted()
{
  const Seen l[] = {{1, 1, -50}};
  const Survey s = survey(l, 1);
  scores(s, 300, 200, 0);
  TEST_ASSERT_EQUAL_UINT16(1, s.networks);
}

// Primary 13 above (secondary 17 outside 1..14): only the primary, 11: 50*3 = 150.
void test_secondary_outside_range_ignored()
{
  const Seen l[] = {{13, 1, -50}};
  scores(survey(l, 1), 0, 0, 150);
}

// Primary 0 and 15 are ignored and not counted.
void test_bad_primary_ignored()
{
  const Seen l[] = {{0, 0, -50}, {15, 0, -50}};
  const Survey s = survey(l, 2);
  scores(s, 0, 0, 0);
  TEST_ASSERT_EQUAL_UINT16(0, s.networks);
}

// -50 on 6: 1 and 11 tie at 0; previous 11 wins over the lower 1.
void test_tie_prefers_previous()
{
  const Seen l[] = {{6, 0, -50}};
  TEST_ASSERT_EQUAL_UINT8(11, pick(survey(l, 1), 11, 1));
}

// -50 on 6 (1 and 11 tie): previous 6 not lowest -> fallback 11; fallback 6 too -> lower 1.
void test_tie_prefers_fallback_then_lower()
{
  const Seen l[] = {{6, 0, -50}};
  const Survey s = survey(l, 1);
  TEST_ASSERT_EQUAL_UINT8(11, pick(s, 6, 11));
  TEST_ASSERT_EQUAL_UINT8(1, pick(s, 6, 6));
}

// -40 on 1 (w 60 -> 300), -30 on 6 (w 70 -> 350), three -90 on 11 (w 10 -> 3*50 = 150) -> 11.
void test_strong_beats_many_weak()
{
  const Seen l[] = {{1, 0, -40}, {6, 0, -30}, {11, 0, -90}, {11, 0, -90}, {11, 0, -90}};
  const Survey s = survey(l, 5);
  scores(s, 300, 350, 150);
  TEST_ASSERT_EQUAL_UINT8(11, pick(s, 6, 6));
  TEST_ASSERT_EQUAL_UINT16(5, s.networks);
}

// The chosen line, whole text and length.
void test_format_chosen_exact()
{
  Survey s;
  s.score[0] = 42;
  s.score[1] = 17;
  s.score[2] = 0;
  s.networks = 9;
  char buf[96];
  const char *want = "AP channel 11 chosen (score 1:42 6:17 11:0, 9 networks seen)";
  TEST_ASSERT_EQUAL_size_t(std::strlen(want), format_chosen(s, 11, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING(want, buf);
}

// The failure line of every reason.
void test_format_failed_exact_each_reason()
{
  char buf[96];
  const struct
  {
    Fail f;
    const char *want;
  } cases[] = {
      {Fail::RadioBusy, "AP channel 6 (default): scan failed: radio busy"},
      {Fail::StartRefused, "AP channel 6 (default): scan failed: scan start refused"},
      {Fail::DriverFailed, "AP channel 6 (default): scan failed: driver reported a failure"},
      {Fail::Timeout, "AP channel 6 (default): scan failed: timeout"},
      {Fail::Aborted, "AP channel 6 (default): scan failed: aborted"},
  };
  for (const auto &c : cases)
  {
    TEST_ASSERT_EQUAL_size_t(std::strlen(c.want), format_failed(6, c.f, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING(c.want, buf);
  }
}

// A 16-byte buffer: 15 characters and NUL, length 15; cap 0 writes nothing.
void test_format_truncates()
{
  char buf[16];
  std::memset(buf, 'x', sizeof buf);
  TEST_ASSERT_EQUAL_size_t(15, format_failed(6, Fail::Timeout, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("AP channel 6 (d", buf);
  const Survey s;
  TEST_ASSERT_EQUAL_size_t(15, format_chosen(s, 1, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("AP channel 1 ch", buf);
  TEST_ASSERT_EQUAL_size_t(0, format_chosen(s, 1, nullptr, 0));
}

// Deadline: 14 channels x dwell + 1000 ms.
void test_survey_deadline()
{
  TEST_ASSERT_EQUAL_UINT32(2680, survey_deadline_ms(120));
  TEST_ASSERT_EQUAL_UINT32(1000, survey_deadline_ms(0));
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_weight_boundaries);
  RUN_TEST(test_empty_survey_keeps_previous);
  RUN_TEST(test_empty_survey_default_when_previous_not_candidate);
  RUN_TEST(test_one_strong_ap_on_6_picks_1);
  RUN_TEST(test_crowded_1_and_6_picks_11);
  RUN_TEST(test_overlap_from_3);
  RUN_TEST(test_overlap_from_9);
  RUN_TEST(test_overlap_span_5_is_zero);
  RUN_TEST(test_ht40_secondary_counted);
  RUN_TEST(test_secondary_outside_range_ignored);
  RUN_TEST(test_bad_primary_ignored);
  RUN_TEST(test_tie_prefers_previous);
  RUN_TEST(test_tie_prefers_fallback_then_lower);
  RUN_TEST(test_strong_beats_many_weak);
  RUN_TEST(test_format_chosen_exact);
  RUN_TEST(test_format_failed_exact_each_reason);
  RUN_TEST(test_format_truncates);
  RUN_TEST(test_survey_deadline);
  return UNITY_END();
}
