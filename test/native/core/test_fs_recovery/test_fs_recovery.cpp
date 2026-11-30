// Native tests of lib/core/core_fs_recovery (LittleFS mount recovery decision, Z-870).
// Run: pio test -e native -f native/core/test_fs_recovery

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "fs_recovery.h"

using fs_recovery::Action;
using fs_recovery::Fault;
using fs_recovery::MountProbe;
using fs_recovery::RegisterResult;

namespace
{
// Probe with the given fields.
MountProbe probe(RegisterResult r, bool blank, bool magic, bool read_ok = true)
{
  MountProbe p;
  p.result = r;
  p.blocks_blank = blank;
  p.magic_found = magic;
  p.read_ok = read_ok;
  return p;
}
} // namespace

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// Fail on blank blocks (first start): format.
void test_fail_blank_formats()
{
  const auto d = fs_recovery::decide(probe(RegisterResult::Fail, true, false));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Format), static_cast<int>(d.action));
  TEST_ASSERT_EQUAL(static_cast<int>(Fault::None), static_cast<int>(d.fault));
}

// Fail on non-blank blocks without the littlefs name (corrupt): format.
void test_fail_no_magic_formats()
{
  const auto d = fs_recovery::decide(probe(RegisterResult::Fail, false, false));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Format), static_cast<int>(d.action));
}

// Fail with the littlefs name present (version error, no memory inside lfs): kept, degraded.
void test_fail_magic_keeps_data()
{
  const auto d = fs_recovery::decide(probe(RegisterResult::Fail, false, true));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Degraded), static_cast<int>(d.action));
  TEST_ASSERT_EQUAL(static_cast<int>(Fault::KeptData), static_cast<int>(d.fault));
}

// Fail when the probe could not read the flash: degraded, never formatted.
void test_fail_read_error_degraded()
{
  const auto d = fs_recovery::decide(probe(RegisterResult::Fail, true, false, false));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Degraded), static_cast<int>(d.action));
  TEST_ASSERT_EQUAL(static_cast<int>(Fault::ReadFailed), static_cast<int>(d.fault));
}

// Every other register error is degraded with its own fault, whatever the blocks hold.
void test_other_errors_degraded()
{
  const RegisterResult rs[] = {RegisterResult::NoMem, RegisterResult::InvalidState, RegisterResult::NotFound,
                               RegisterResult::Other};
  const Fault fs[] = {Fault::NoMemory, Fault::InvalidState, Fault::NotFound, Fault::Other};
  for (int i = 0; i < 4; ++i)
  {
    for (int b = 0; b < 4; ++b)
    {
      const auto d = fs_recovery::decide(probe(rs[i], (b & 1) != 0, (b & 2) != 0));
      TEST_ASSERT_EQUAL(static_cast<int>(Action::Degraded), static_cast<int>(d.action));
      TEST_ASSERT_EQUAL(static_cast<int>(fs[i]), static_cast<int>(d.fault));
    }
  }
}

// A register call that mounted: retry through the Arduino layer.
void test_ok_retries()
{
  const auto d = fs_recovery::decide(probe(RegisterResult::Ok, false, true));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Retry), static_cast<int>(d.action));
}

// Erased check: all 0xFF, one byte differing, empty.
void test_all_erased()
{
  std::uint8_t buf[64];
  std::memset(buf, 0xFF, sizeof buf);
  TEST_ASSERT_TRUE(fs_recovery::all_erased(buf, sizeof buf));
  buf[63] = 0xFE;
  TEST_ASSERT_FALSE(fs_recovery::all_erased(buf, sizeof buf));
  TEST_ASSERT_TRUE(fs_recovery::all_erased(nullptr, 0));
}

// Magic at the superblock offset 8, at the very end, cut short and absent.
void test_has_magic()
{
  std::uint8_t buf[32] = {};
  std::memcpy(buf + 8, "littlefs", 8);
  TEST_ASSERT_TRUE(fs_recovery::has_magic(buf, sizeof buf));
  std::uint8_t end[16] = {};
  std::memcpy(end + 8, "littlefs", 8);
  TEST_ASSERT_TRUE(fs_recovery::has_magic(end, sizeof end));
  TEST_ASSERT_FALSE(fs_recovery::has_magic(end, sizeof end - 1));
  std::uint8_t none[32] = {};
  std::memcpy(none + 8, "littlefz", 8);
  TEST_ASSERT_FALSE(fs_recovery::has_magic(none, sizeof none));
  TEST_ASSERT_FALSE(fs_recovery::has_magic(nullptr, 0));
}

// API names of every fault.
void test_fault_names()
{
  TEST_ASSERT_EQUAL_STRING("none", fs_recovery::fault_name(Fault::None));
  TEST_ASSERT_EQUAL_STRING("no_memory", fs_recovery::fault_name(Fault::NoMemory));
  TEST_ASSERT_EQUAL_STRING("invalid_state", fs_recovery::fault_name(Fault::InvalidState));
  TEST_ASSERT_EQUAL_STRING("not_found", fs_recovery::fault_name(Fault::NotFound));
  TEST_ASSERT_EQUAL_STRING("kept_data", fs_recovery::fault_name(Fault::KeptData));
  TEST_ASSERT_EQUAL_STRING("read_failed", fs_recovery::fault_name(Fault::ReadFailed));
  TEST_ASSERT_EQUAL_STRING("format_failed", fs_recovery::fault_name(Fault::FormatFailed));
  TEST_ASSERT_EQUAL_STRING("other", fs_recovery::fault_name(Fault::Other));
  TEST_ASSERT_EQUAL_STRING("other", fs_recovery::fault_name(static_cast<Fault>(99)));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fail_blank_formats);
  RUN_TEST(test_fail_no_magic_formats);
  RUN_TEST(test_fail_magic_keeps_data);
  RUN_TEST(test_fail_read_error_degraded);
  RUN_TEST(test_other_errors_degraded);
  RUN_TEST(test_ok_retries);
  RUN_TEST(test_all_erased);
  RUN_TEST(test_has_magic);
  RUN_TEST(test_fault_names);
  return UNITY_END();
}
