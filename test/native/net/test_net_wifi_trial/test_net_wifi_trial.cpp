// Tests of lib/net/net_wifi_trial: states, failure reasons, restart times and input checks of the Wi-Fi setup trial.
// Run: pio test -e native -f native/net/test_net_wifi_trial

#include <unity.h>

#include <cstring>

#include "net_wifi_trial.h"

using namespace wifi_trial;

namespace
{

constexpr uint32_t kT0 = 1000;
constexpr uint32_t kDeadline = 40000;

// A trial started at kT0 with kDeadline.
Trial started()
{
  Trial t;
  t.start(kT0, kDeadline);
  return t;
}

// A trial stored (Restarting) at kT0 + 5000.
Trial stored_trial()
{
  Trial t = started();
  t.got_ip(kT0 + 4000);
  t.stored(true, kT0 + 5000);
  return t;
}

// Password check of `text` (strlen).
Refusal pass(const char *text)
{
  return check_password(text, std::strlen(text));
}

} // namespace

// Nothing to reset: every test builds its own Trial.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// A new trial starts from Idle into Connecting.
void test_start_from_idle()
{
  Trial t;
  TEST_ASSERT_TRUE(t.start(kT0, kDeadline));
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  TEST_ASSERT_TRUE(Reason::None == t.reason());
}

// A running trial refuses a second start (busy).
void test_start_busy()
{
  Trial t = started();
  TEST_ASSERT_FALSE(t.start(kT0 + 1, kDeadline));
  t.got_ip(kT0 + 2);
  TEST_ASSERT_FALSE(t.start(kT0 + 3, kDeadline));
  t.stored(true, kT0 + 4);
  TEST_ASSERT_FALSE(t.start(kT0 + 5, kDeadline));
}

// After a failure a new trial starts and clears the reason.
void test_start_after_failure()
{
  Trial t = started();
  t.disconnected(201, kT0 + 10);
  TEST_ASSERT_TRUE(State::Failed == t.state());
  TEST_ASSERT_TRUE(t.start(kT0 + 20, kDeadline));
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  TEST_ASSERT_TRUE(Reason::None == t.reason());
}

// One handshake failure is not yet a wrong password.
void test_one_handshake_failure_keeps_connecting()
{
  Trial t = started();
  t.disconnected(15, kT0 + 10);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
}

// Two handshake failures (any of 15, 14, 202, 204) end as a wrong password.
void test_two_handshake_failures_wrong_password()
{
  const uint16_t codes[] = {15, 14, 202, 204};
  for (const uint16_t c : codes)
  {
    Trial t = started();
    t.disconnected(c, kT0 + 10);
    t.disconnected(c, kT0 + 20);
    TEST_ASSERT_TRUE(State::Failed == t.state());
    TEST_ASSERT_TRUE(Reason::WrongPassword == t.reason());
  }
}

// A missing network (201, 210, 211, 212) ends as not found at once.
void test_not_found_reason_codes()
{
  const uint16_t codes[] = {201, 210, 211, 212};
  for (const uint16_t c : codes)
  {
    Trial t = started();
    t.disconnected(c, kT0 + 10);
    TEST_ASSERT_TRUE(Reason::NotFound == t.reason());
  }
}

// Another disconnect reason changes nothing.
void test_other_reason_ignored()
{
  Trial t = started();
  t.disconnected(8, kT0 + 10);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
}

// One scan without the SSID is tolerated, the second ends as not found.
void test_two_scan_misses_not_found()
{
  Trial t = started();
  t.scan_missed(kT0 + 10);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  t.scan_missed(kT0 + 20);
  TEST_ASSERT_TRUE(Reason::NotFound == t.reason());
}

// Associated without an address: still connecting at 14999 ms, no address at 15000 ms.
void test_no_address_boundary()
{
  Trial t = started();
  t.associated(kT0 + 100);
  t.step(kT0 + 100 + kNoAddressMs - 1);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  t.step(kT0 + 100 + kNoAddressMs);
  TEST_ASSERT_TRUE(Reason::NoAddress == t.reason());
}

// The deadline: one ms before it still connecting, at it a timeout.
void test_deadline_boundary()
{
  Trial t = started();
  t.step(kT0 + kDeadline - 1);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  t.step(kT0 + kDeadline);
  TEST_ASSERT_TRUE(Reason::Timeout == t.reason());
}

// The first step after a failure drops the trial once.
void test_failure_drops_once()
{
  Trial t = started();
  t.disconnected(201, kT0 + 10);
  TEST_ASSERT_TRUE(t.step(kT0 + 11).drop_trial);
  TEST_ASSERT_FALSE(t.step(kT0 + 12).drop_trial);
}

// An address moves to Saving; the deadline no longer applies.
void test_got_ip_saving()
{
  Trial t = started();
  t.got_ip(kT0 + 10);
  TEST_ASSERT_TRUE(State::Saving == t.state());
  const Action a = t.step(kT0 + kDeadline + 1);
  TEST_ASSERT_TRUE(State::Saving == t.state());
  TEST_ASSERT_FALSE(a.drop_trial);
  TEST_ASSERT_FALSE(a.restart);
}

// A successful store moves to Restarting.
void test_stored_ok_restarting()
{
  Trial t = stored_trial();
  TEST_ASSERT_TRUE(State::Restarting == t.state());
}

// A failed store ends as saveFailed and drops the trial.
void test_stored_failed()
{
  Trial t = started();
  t.got_ip(kT0 + 10);
  t.stored(false, kT0 + 20);
  TEST_ASSERT_TRUE(Reason::SaveFailed == t.reason());
  TEST_ASSERT_TRUE(t.step(kT0 + 21).drop_trial);
}

// Seen by the page: restart 10000 ms after the first read, not at 9999 ms; a later read does not move it.
void test_seen_restart_boundary()
{
  Trial t = stored_trial();
  t.seen(kT0 + 6000);
  t.seen(kT0 + 8000);
  TEST_ASSERT_FALSE(t.step(kT0 + 6000 + kSeenRestartMs - 1).restart);
  TEST_ASSERT_TRUE(t.step(kT0 + 6000 + kSeenRestartMs).restart);
}

// Never seen: restart 45000 ms after the store, not at 44999 ms (since 0.32.0; 90 s before).
void test_unseen_restart_boundary()
{
  Trial t = stored_trial();
  TEST_ASSERT_EQUAL_UINT32(45000, kUnseenRestartMs);
  TEST_ASSERT_FALSE(t.step(kT0 + 5000 + 44999).restart);
  TEST_ASSERT_TRUE(t.step(kT0 + 5000 + 45000).restart);
}

// Seen late: the store-based restart stays the earlier one.
void test_seen_late_keeps_unseen_limit()
{
  Trial t = stored_trial();
  t.seen(kT0 + 5000 + 40000);
  TEST_ASSERT_TRUE(t.step(kT0 + 5000 + kUnseenRestartMs).restart);
}

// Countdown rounded up to whole seconds, 0 at the restart and outside Restarting.
void test_restart_countdown()
{
  Trial t = stored_trial();
  TEST_ASSERT_EQUAL_UINT32(45, t.restart_in_s(kT0 + 5000));
  t.seen(kT0 + 6000);
  TEST_ASSERT_EQUAL_UINT32(10, t.restart_in_s(kT0 + 6000));
  TEST_ASSERT_EQUAL_UINT32(1, t.restart_in_s(kT0 + 15999));
  TEST_ASSERT_EQUAL_UINT32(0, t.restart_in_s(kT0 + 16000));
  TEST_ASSERT_EQUAL_UINT32(0, started().restart_in_s(kT0));
}

// Millisecond counter wrap during a trial.
void test_millis_wrap()
{
  Trial t;
  t.start(0xFFFFF000u, kDeadline);
  t.step(0xFFFFF000u + kDeadline - 1);
  TEST_ASSERT_TRUE(State::Connecting == t.state());
  t.step(0xFFFFF000u + kDeadline);
  TEST_ASSERT_TRUE(Reason::Timeout == t.reason());
}

// Events outside their state change nothing.
void test_events_outside_state_ignored()
{
  Trial t;
  t.got_ip(1);
  t.stored(true, 2);
  t.seen(3);
  t.scan_missed(4);
  t.disconnected(201, 5);
  TEST_ASSERT_TRUE(State::Idle == t.state());
  TEST_ASSERT_FALSE(t.step(6).drop_trial);
}

// API names of every state and reason.
void test_names()
{
  TEST_ASSERT_EQUAL_STRING("idle", state_name(State::Idle));
  TEST_ASSERT_EQUAL_STRING("connecting", state_name(State::Connecting));
  TEST_ASSERT_EQUAL_STRING("saving", state_name(State::Saving));
  TEST_ASSERT_EQUAL_STRING("restarting", state_name(State::Restarting));
  TEST_ASSERT_EQUAL_STRING("failed", state_name(State::Failed));
  TEST_ASSERT_EQUAL_STRING("", reason_name(Reason::None));
  TEST_ASSERT_EQUAL_STRING("wrongPassword", reason_name(Reason::WrongPassword));
  TEST_ASSERT_EQUAL_STRING("notFound", reason_name(Reason::NotFound));
  TEST_ASSERT_EQUAL_STRING("noAddress", reason_name(Reason::NoAddress));
  TEST_ASSERT_EQUAL_STRING("timeout", reason_name(Reason::Timeout));
  TEST_ASSERT_EQUAL_STRING("saveFailed", reason_name(Reason::SaveFailed));
}

// The deadline adds a 14-channel scan, the margin and the DHCP wait to the connect timeout.
void test_deadline_value()
{
  TEST_ASSERT_EQUAL_UINT32(10000 + 14 * 120 + 1000 + 15000, deadline_ms(10000, 120));
}

// SSID length 0 and 33 refused, 1 and 32 accepted, a control byte refused.
void test_check_ssid()
{
  const char s33[] = "123456789012345678901234567890123";
  TEST_ASSERT_TRUE(Refusal::Invalid == check_ssid("", 0));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_ssid(nullptr, 3));
  TEST_ASSERT_TRUE(Refusal::None == check_ssid("a", 1));
  TEST_ASSERT_TRUE(Refusal::None == check_ssid(s33, 32));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_ssid(s33, 33));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_ssid("ab\ncd", 5));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_ssid("ab\x7f", 3));
}

// Password: empty, 8, 63 and 64 hex accepted; 7, 64 non-hex, 65 and a control character refused.
void test_check_password()
{
  const char p65[] = "12345678901234567890123456789012345678901234567890123456789012345";
  char buf[66];
  TEST_ASSERT_TRUE(Refusal::None == pass(""));
  TEST_ASSERT_TRUE(Refusal::Invalid == pass("1234567"));
  TEST_ASSERT_TRUE(Refusal::None == pass("12345678"));
  TEST_ASSERT_TRUE(Refusal::None == check_password(p65, 63));
  std::memcpy(buf, "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789", 65);
  TEST_ASSERT_TRUE(Refusal::None == check_password(buf, 64));
  buf[10] = 'g';
  TEST_ASSERT_TRUE(Refusal::Invalid == check_password(buf, 64));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_password(p65, 65));
  TEST_ASSERT_TRUE(Refusal::Invalid == pass("1234\t5678"));
  TEST_ASSERT_TRUE(Refusal::Invalid == check_password(nullptr, 8));
}

// A "not found" disconnect of a connect by map asks once for a connect by name and does not fail.
void test_map_attempt_not_found_retries_by_name()
{
  const uint16_t codes[] = {201, 210, 211, 212};
  for (const uint16_t c : codes)
  {
    Trial t = started();
    t.map_attempt();
    t.disconnected(c, kT0 + 10);
    TEST_ASSERT_TRUE(State::Connecting == t.state());
    TEST_ASSERT_TRUE(t.step(kT0 + 20).connect_by_name);
    TEST_ASSERT_FALSE(t.step(kT0 + 30).connect_by_name);
  }
}

// The connect by name is asked only once per trial: a second mapped "not found" fails.
void test_map_attempt_retry_only_once()
{
  Trial t = started();
  t.map_attempt();
  t.disconnected(201, kT0 + 10);
  t.step(kT0 + 20);
  t.map_attempt();
  t.disconnected(201, kT0 + 30);
  TEST_ASSERT_TRUE(Reason::NotFound == t.reason());
  TEST_ASSERT_FALSE(t.step(kT0 + 40).connect_by_name);
}

// Handshake failures of a connect by map still count as a wrong password.
void test_handshake_failure_on_map_attempt_counts()
{
  Trial t = started();
  t.map_attempt();
  t.disconnected(15, kT0 + 10);
  t.disconnected(15, kT0 + 20);
  TEST_ASSERT_TRUE(Reason::WrongPassword == t.reason());
  TEST_ASSERT_FALSE(t.step(kT0 + 30).connect_by_name);
}

// Connecting before the association is the stage Join.
void test_stage_join_until_associated()
{
  Trial t = started();
  TEST_ASSERT_TRUE(wifi_trial::Stage::Join == t.stage());
  TEST_ASSERT_EQUAL_STRING("join", wifi_trial::stage_name(t.stage()));
}

// After the association the stage is Address (back to Join after a drop).
void test_stage_address_after_associated()
{
  Trial t = started();
  t.associated(kT0 + 100);
  TEST_ASSERT_TRUE(wifi_trial::Stage::Address == t.stage());
  TEST_ASSERT_EQUAL_STRING("address", wifi_trial::stage_name(t.stage()));
  t.disconnected(8, kT0 + 200);
  TEST_ASSERT_TRUE(wifi_trial::Stage::Join == t.stage());
}

// Saving = Save, Restarting = Restart, Idle and Failed = None.
void test_stage_save_restart_none()
{
  Trial t = started();
  t.got_ip(kT0 + 10);
  TEST_ASSERT_EQUAL_STRING("save", wifi_trial::stage_name(t.stage()));
  t.stored(true, kT0 + 20);
  TEST_ASSERT_EQUAL_STRING("restart", wifi_trial::stage_name(t.stage()));
  TEST_ASSERT_TRUE(wifi_trial::Stage::None == Trial().stage());
  Trial f = started();
  f.disconnected(201, kT0 + 10);
  TEST_ASSERT_TRUE(wifi_trial::Stage::None == f.stage());
  TEST_ASSERT_EQUAL_STRING("", wifi_trial::stage_name(f.stage()));
}

// Join counts down to the trial deadline.
void test_remaining_join_counts_down()
{
  Trial t = started();
  TEST_ASSERT_EQUAL_UINT32(kDeadline, t.remaining_ms(kT0));
  TEST_ASSERT_EQUAL_UINT32(kDeadline - 1500, t.remaining_ms(kT0 + 1500));
}

// Address counts kNoAddressMs from the association.
void test_remaining_address_from_association()
{
  Trial t = started();
  t.associated(kT0 + 3000);
  TEST_ASSERT_EQUAL_UINT32(wifi_trial::kNoAddressMs - 500, t.remaining_ms(kT0 + 3500));
}

// Restart counts to the restart, in step with restart_in_s.
void test_remaining_restart_matches_restart_in_s()
{
  Trial t = stored_trial();
  TEST_ASSERT_EQUAL_UINT32(kUnseenRestartMs, t.remaining_ms(kT0 + 5000));
  t.seen(kT0 + 6000);
  TEST_ASSERT_EQUAL_UINT32(10000, t.remaining_ms(kT0 + 6000));
  TEST_ASSERT_EQUAL_UINT32(t.restart_in_s(kT0 + 6500), (t.remaining_ms(kT0 + 6500) + 999) / 1000);
}

// Past the end of a stage (and in Save) the time left is 0, never negative.
void test_remaining_never_negative()
{
  Trial t = started();
  TEST_ASSERT_EQUAL_UINT32(0, t.remaining_ms(kT0 + kDeadline + 5000));
  t.associated(kT0);
  TEST_ASSERT_EQUAL_UINT32(0, t.remaining_ms(kT0 + wifi_trial::kNoAddressMs + 1));
  t.got_ip(kT0 + 10);
  TEST_ASSERT_EQUAL_UINT32(0, t.remaining_ms(kT0 + 20));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_start_from_idle);
  RUN_TEST(test_start_busy);
  RUN_TEST(test_start_after_failure);
  RUN_TEST(test_one_handshake_failure_keeps_connecting);
  RUN_TEST(test_two_handshake_failures_wrong_password);
  RUN_TEST(test_not_found_reason_codes);
  RUN_TEST(test_other_reason_ignored);
  RUN_TEST(test_two_scan_misses_not_found);
  RUN_TEST(test_no_address_boundary);
  RUN_TEST(test_deadline_boundary);
  RUN_TEST(test_failure_drops_once);
  RUN_TEST(test_got_ip_saving);
  RUN_TEST(test_stored_ok_restarting);
  RUN_TEST(test_stored_failed);
  RUN_TEST(test_seen_restart_boundary);
  RUN_TEST(test_unseen_restart_boundary);
  RUN_TEST(test_seen_late_keeps_unseen_limit);
  RUN_TEST(test_restart_countdown);
  RUN_TEST(test_millis_wrap);
  RUN_TEST(test_events_outside_state_ignored);
  RUN_TEST(test_names);
  RUN_TEST(test_deadline_value);
  RUN_TEST(test_check_ssid);
  RUN_TEST(test_check_password);
  RUN_TEST(test_map_attempt_not_found_retries_by_name);
  RUN_TEST(test_map_attempt_retry_only_once);
  RUN_TEST(test_handshake_failure_on_map_attempt_counts);
  RUN_TEST(test_stage_join_until_associated);
  RUN_TEST(test_stage_address_after_associated);
  RUN_TEST(test_stage_save_restart_none);
  RUN_TEST(test_remaining_join_counts_down);
  RUN_TEST(test_remaining_address_from_association);
  RUN_TEST(test_remaining_restart_matches_restart_in_s);
  RUN_TEST(test_remaining_never_negative);
  return UNITY_END();
}
