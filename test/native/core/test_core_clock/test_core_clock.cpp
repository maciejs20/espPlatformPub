// Native tests of lib/core/core_clock: the valid-time bound, the API and Polish names of every time source (and of a
// value outside the enum), the RTC store decisions (bound, log once per result change, Z-781/Z-782) and every outcome
// of the start restore with the steps it must not run (Z-781), the API epoch, the log clock pair and the step of a
// "sync now" request.
// pio test -e native
#include <unity.h>

#include <cstdint>

#include "core_clock.h"

using core_clock::RestoreIo;
using core_clock::RestoreOutcome;
using core_clock::RestoreResult;
using core_clock::StoreResult;
using core_clock::TimeSource;

namespace
{

// Scripted board answers and call counters of the fake RestoreIo; reset by setUp().
struct Fake
{
  uint8_t control1_bus;
  bool trusted;
  uint8_t read_bus;
  bool valid;
  int64_t epoch;
  bool set_ok;
  int control1_calls;
  int read_calls;
  int set_calls;
  int64_t set_epoch;
};

Fake s_fake{};

// Fake Control_1 check: counts the call and answers from s_fake.
uint8_t fake_control1(bool &trusted)
{
  ++s_fake.control1_calls;
  trusted = s_fake.trusted;
  return s_fake.control1_bus;
}

// Fake time block read: counts the call and answers from s_fake.
uint8_t fake_read(int64_t &epoch, bool &valid)
{
  ++s_fake.read_calls;
  epoch = s_fake.epoch;
  valid = s_fake.valid;
  return s_fake.read_bus;
}

// Fake system clock: counts the call, keeps the epoch and answers from s_fake.
bool fake_set(int64_t epoch)
{
  ++s_fake.set_calls;
  s_fake.set_epoch = epoch;
  return s_fake.set_ok;
}

// RestoreIo over the fakes with the bus state `bus_up`.
RestoreIo io(bool bus_up)
{
  return RestoreIo{ bus_up, fake_control1, fake_read, fake_set };
}

// Asserts the call counts of the three steps.
void expect_calls(int control1, int read, int set)
{
  TEST_ASSERT_EQUAL_INT(control1, s_fake.control1_calls);
  TEST_ASSERT_EQUAL_INT(read, s_fake.read_calls);
  TEST_ASSERT_EQUAL_INT(set, s_fake.set_calls);
}

// Asserts the outcome of a restore result.
void expect_outcome(RestoreOutcome want, const RestoreResult &r)
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want), static_cast<uint8_t>(r.outcome));
}

} // namespace

// Unity hook: a chip that answers with a valid trusted time and a clock that takes it.
void setUp()
{
  s_fake = Fake{ 0, true, 0, true, 1709210096, true, 0, 0, 0, 0 };
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// The bound is 1 700 000 000: equal is storable, one second below is not.
void test_bound_and_storable()
{
  TEST_ASSERT_EQUAL_INT64(1700000000, core_clock::kMinValidEpoch);
  TEST_ASSERT_TRUE(core_clock::storable(core_clock::kMinValidEpoch));
  TEST_ASSERT_TRUE(core_clock::storable(core_clock::kMinValidEpoch + 1));
  TEST_ASSERT_FALSE(core_clock::storable(core_clock::kMinValidEpoch - 1));
  TEST_ASSERT_FALSE(core_clock::storable(0));
}

// API names of every source; a value outside the enum reads "none".
void test_source_names()
{
  TEST_ASSERT_EQUAL_STRING("none", core_clock::time_source_name(TimeSource::None));
  TEST_ASSERT_EQUAL_STRING("rtc", core_clock::time_source_name(TimeSource::Rtc));
  TEST_ASSERT_EQUAL_STRING("ntp", core_clock::time_source_name(TimeSource::Ntp));
  TEST_ASSERT_EQUAL_STRING("set", core_clock::time_source_name(TimeSource::Set));
  TEST_ASSERT_EQUAL_STRING("kept", core_clock::time_source_name(TimeSource::Kept));
  TEST_ASSERT_EQUAL_STRING("none", core_clock::time_source_name(static_cast<TimeSource>(5)));
  TEST_ASSERT_EQUAL_STRING("none", core_clock::time_source_name(static_cast<TimeSource>(255)));
}

// Polish self-test names of every source (Z-783); a value outside the enum reads "brak".
void test_source_labels()
{
  TEST_ASSERT_EQUAL_STRING("brak", core_clock::time_source_label(TimeSource::None));
  TEST_ASSERT_EQUAL_STRING("zegar RTC", core_clock::time_source_label(TimeSource::Rtc));
  TEST_ASSERT_EQUAL_STRING("NTP", core_clock::time_source_label(TimeSource::Ntp));
  TEST_ASSERT_EQUAL_STRING("SetDateTime", core_clock::time_source_label(TimeSource::Set));
  TEST_ASSERT_EQUAL_STRING("zachowany po restarcie", core_clock::time_source_label(TimeSource::Kept));
  TEST_ASSERT_EQUAL_STRING("brak", core_clock::time_source_label(static_cast<TimeSource>(5)));
}

// Source at net start (F6): the RTC restore wins, a valid clock without it was kept by a software restart, below the
// bound the clock is not set.
void test_start_source()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TimeSource::Rtc),
                          static_cast<uint8_t>(core_clock::start_source(true, core_clock::kMinValidEpoch)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TimeSource::Rtc),
                          static_cast<uint8_t>(core_clock::start_source(true, 0)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TimeSource::Kept),
                          static_cast<uint8_t>(core_clock::start_source(false, core_clock::kMinValidEpoch)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TimeSource::None),
                          static_cast<uint8_t>(core_clock::start_source(false, core_clock::kMinValidEpoch - 1)));
}

// Log once per result change: the first result after the None start is logged (a first failure too, F2), a repeat is
// not, every change is (a skip below the bound included, Z-782).
void test_store_log_once_per_change()
{
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::None, StoreResult::Failed));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::None, StoreResult::Written));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::None, StoreResult::BelowBound));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::Failed, StoreResult::Written));
  TEST_ASSERT_FALSE(core_clock::store_log_needed(StoreResult::Written, StoreResult::Written));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::Written, StoreResult::Failed));
  TEST_ASSERT_FALSE(core_clock::store_log_needed(StoreResult::Failed, StoreResult::Failed));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::Written, StoreResult::BelowBound));
  TEST_ASSERT_FALSE(core_clock::store_log_needed(StoreResult::BelowBound, StoreResult::BelowBound));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::BelowBound, StoreResult::Written));
  TEST_ASSERT_TRUE(core_clock::store_log_needed(StoreResult::Failed, StoreResult::BelowBound));
}

// Checks one RtcState.
void expect_state(bool chip, bool valid, core_clock::RtcState st)
{
  TEST_ASSERT_EQUAL(chip, st.chip_ok);
  TEST_ASSERT_EQUAL(valid, st.time_valid);
}

// Restore outcome -> state (F4, operator 2026-10-23): bus failures are a chip fault, a working chip without a valid
// time only lacks the time.
void test_state_after_restore()
{
  expect_state(true, true, core_clock::state_after_restore(RestoreOutcome::Restored));
  expect_state(true, true, core_clock::state_after_restore(RestoreOutcome::SetFailed));
  expect_state(true, false, core_clock::state_after_restore(RestoreOutcome::Untrusted));
  expect_state(true, false, core_clock::state_after_restore(RestoreOutcome::Invalid));
  expect_state(false, false, core_clock::state_after_restore(RestoreOutcome::BusDown));
  expect_state(false, false, core_clock::state_after_restore(RestoreOutcome::Control1Failed));
  expect_state(false, false, core_clock::state_after_restore(RestoreOutcome::ReadFailed));
}

// Store result -> state: a write sets the time valid (the warning clears), a failure is a chip fault that keeps the
// time flag, no write keeps everything.
void test_state_after_store()
{
  const core_clock::RtcState no_time{ true, false };
  expect_state(true, true, core_clock::state_after_store(no_time, StoreResult::Written));
  expect_state(false, false, core_clock::state_after_store(no_time, StoreResult::Failed));
  expect_state(false, true, core_clock::state_after_store({ true, true }, StoreResult::Failed));
  expect_state(true, false, core_clock::state_after_store(no_time, StoreResult::BelowBound));
  expect_state(false, true, core_clock::state_after_store({ false, true }, StoreResult::None));
}

// Every step succeeds: the system clock gets the chip's time, each step runs once.
void test_restore_ok()
{
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::Restored, r);
  TEST_ASSERT_EQUAL_UINT8(0, r.bus);
  TEST_ASSERT_EQUAL_INT64(1709210096, r.epoch);
  TEST_ASSERT_EQUAL_INT64(1709210096, s_fake.set_epoch);
  expect_calls(1, 1, 1);
}

// Bus down: nothing is called.
void test_restore_bus_down()
{
  const RestoreResult r = core_clock::restore(io(false));
  expect_outcome(RestoreOutcome::BusDown, r);
  TEST_ASSERT_EQUAL_UINT8(0, r.bus);
  TEST_ASSERT_EQUAL_INT64(0, r.epoch);
  expect_calls(0, 0, 0);
}

// Control_1 check fails on the bus: its result is reported, the time is neither read nor set.
void test_restore_control1_failed()
{
  s_fake.control1_bus = 2;
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::Control1Failed, r);
  TEST_ASSERT_EQUAL_UINT8(2, r.bus);
  expect_calls(1, 0, 0);
}

// Counter found stopped or in 12 h mode: the time block is not read (Z-779, Z-780).
void test_restore_untrusted()
{
  s_fake.trusted = false;
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::Untrusted, r);
  TEST_ASSERT_EQUAL_UINT8(0, r.bus);
  expect_calls(1, 0, 0);
}

// Time block read fails on the bus: its result is reported, the clock is not set.
void test_restore_read_failed()
{
  s_fake.read_bus = 3;
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::ReadFailed, r);
  TEST_ASSERT_EQUAL_UINT8(3, r.bus);
  TEST_ASSERT_EQUAL_INT64(0, r.epoch);
  expect_calls(1, 1, 0);
}

// The chip answers with an invalid time: the clock is not set.
void test_restore_invalid()
{
  s_fake.valid = false;
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::Invalid, r);
  TEST_ASSERT_EQUAL_UINT8(0, r.bus);
  TEST_ASSERT_EQUAL_INT64(0, r.epoch);
  expect_calls(1, 1, 0);
}

// The system clock refuses the time: SetFailed with the epoch read.
void test_restore_set_failed()
{
  s_fake.set_ok = false;
  const RestoreResult r = core_clock::restore(io(true));
  expect_outcome(RestoreOutcome::SetFailed, r);
  TEST_ASSERT_EQUAL_INT64(1709210096, r.epoch);
  expect_calls(1, 1, 1);
}

// API epoch: 0 below the bound, the value at and above it, 0 above the 32-bit range and for a negative time.
void test_api_epoch_bounds()
{
  TEST_ASSERT_EQUAL_UINT32(0, core_clock::api_epoch(core_clock::kMinValidEpoch - 1));
  TEST_ASSERT_EQUAL_UINT32(1700000000U, core_clock::api_epoch(core_clock::kMinValidEpoch));
  TEST_ASSERT_EQUAL_UINT32(1700000001U, core_clock::api_epoch(core_clock::kMinValidEpoch + 1));
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFU, core_clock::api_epoch(INT64_C(0xFFFFFFFF)));
  TEST_ASSERT_EQUAL_UINT32(0, core_clock::api_epoch(INT64_C(0x100000000)));
  TEST_ASSERT_EQUAL_UINT32(0, core_clock::api_epoch(-1));
}

// Log clock with a set clock: the uptime is moved back to the start of the current second.
void test_log_clock_set()
{
  const core_clock::LogClock c = core_clock::log_clock(1762862400, 456789, 100000);
  TEST_ASSERT_EQUAL_UINT32(1762862400U, c.epoch);
  TEST_ASSERT_EQUAL_UINT32(99544, c.uptime_ms);
}

// Log clock at the second boundary and at the last microsecond of a second.
void test_log_clock_usec_limits()
{
  TEST_ASSERT_EQUAL_UINT32(5000, core_clock::log_clock(1762862400, 0, 5000).uptime_ms);
  TEST_ASSERT_EQUAL_UINT32(4001, core_clock::log_clock(1762862400, 999999, 5000).uptime_ms);
}

// Log clock across the millis() wrap: the subtraction wraps like the entry stamps do.
void test_log_clock_wrap()
{
  const core_clock::LogClock c = core_clock::log_clock(1762862400, 500000, 200);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFU - 299U, c.uptime_ms);
}

// Log clock without a set clock: epoch 0 and the reply's own uptime.
void test_log_clock_unset()
{
  const core_clock::LogClock c = core_clock::log_clock(core_clock::kMinValidEpoch - 1, 456789, 100000);
  TEST_ASSERT_EQUAL_UINT32(0, c.epoch);
  TEST_ASSERT_EQUAL_UINT32(100000, c.uptime_ms);
}

// Log clock with a microsecond part outside 0-999999: treated as no usable clock.
void test_log_clock_bad_usec()
{
  TEST_ASSERT_EQUAL_UINT32(0, core_clock::log_clock(1762862400, -1, 7000).epoch);
  TEST_ASSERT_EQUAL_UINT32(7000, core_clock::log_clock(1762862400, -1, 7000).uptime_ms);
  TEST_ASSERT_EQUAL_UINT32(0, core_clock::log_clock(1762862400, 1000000, 7000).epoch);
}

// Sync request step: start SNTP when it never ran, restart it when it runs.
void test_sync_step()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(core_clock::SyncStep::Start),
                          static_cast<uint8_t>(core_clock::sync_step(false)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(core_clock::SyncStep::Restart),
                          static_cast<uint8_t>(core_clock::sync_step(true)));
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_bound_and_storable);
  RUN_TEST(test_source_names);
  RUN_TEST(test_source_labels);
  RUN_TEST(test_start_source);
  RUN_TEST(test_state_after_restore);
  RUN_TEST(test_state_after_store);
  RUN_TEST(test_store_log_once_per_change);
  RUN_TEST(test_restore_ok);
  RUN_TEST(test_restore_bus_down);
  RUN_TEST(test_restore_control1_failed);
  RUN_TEST(test_restore_untrusted);
  RUN_TEST(test_restore_read_failed);
  RUN_TEST(test_restore_invalid);
  RUN_TEST(test_restore_set_failed);
  RUN_TEST(test_api_epoch_bounds);
  RUN_TEST(test_log_clock_set);
  RUN_TEST(test_log_clock_usec_limits);
  RUN_TEST(test_log_clock_wrap);
  RUN_TEST(test_log_clock_unset);
  RUN_TEST(test_log_clock_bad_usec);
  RUN_TEST(test_sync_step);
  return UNITY_END();
}

