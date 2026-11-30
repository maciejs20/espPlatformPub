// Native tests of lib/core/core_fs_probe (stat() kinds, fd exhaustion, read error retry; Z-881).
// Run: pio test -e native -f native/core/test_fs_probe

#include <unity.h>

#include <cerrno>
#include <cstdint>

#include "fs_probe.h"

using fs_probe::FileRead;
using fs_probe::Kind;
using fs_probe::ReadAttempts;
using fs_probe::ReadRetry;

namespace
{
// Delay used by the retry tests (any value; the firmware passes cfg::kCluReadRetryMs).
constexpr std::uint32_t kDelay = 2000;

// Kind as a number for the Unity asserts.
std::uint8_t k(Kind kind)
{
  return static_cast<std::uint8_t>(kind);
}
} // namespace

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// ENOENT: the file is missing.
void test_enoent_is_missing()
{
  TEST_ASSERT_EQUAL_UINT8(k(Kind::Missing), k(fs_probe::classify_error(ENOENT)));
}

// ENOTDIR: a path component is a file, so the entry does not exist.
void test_enotdir_is_missing()
{
  TEST_ASSERT_EQUAL_UINT8(k(Kind::Missing), k(fs_probe::classify_error(ENOTDIR)));
}

// Every other errno (descriptor table full, I/O error, no memory, unknown) leaves existence unknown.
void test_other_errors_are_unreadable()
{
  const int errs[] = {EMFILE, ENFILE, EIO, ENOMEM, EACCES, EINVAL, 0, 9999};
  for (int err : errs)
  {
    TEST_ASSERT_EQUAL_UINT8(k(Kind::Unreadable), k(fs_probe::classify_error(err)));
  }
}

// Mode of a successful stat(): directory, regular file, other node.
void test_classify_mode()
{
  TEST_ASSERT_EQUAL_UINT8(k(Kind::File), k(fs_probe::classify_mode(true, false)));
  TEST_ASSERT_EQUAL_UINT8(k(Kind::Dir), k(fs_probe::classify_mode(false, true)));
  TEST_ASSERT_EQUAL_UINT8(k(Kind::Unreadable), k(fs_probe::classify_mode(false, false)));
}

// Only Missing is absent for the CLU decisions; Unreadable counts as present.
void test_present()
{
  TEST_ASSERT_FALSE(fs_probe::present(Kind::Missing));
  TEST_ASSERT_TRUE(fs_probe::present(Kind::File));
  TEST_ASSERT_TRUE(fs_probe::present(Kind::Dir));
  TEST_ASSERT_TRUE(fs_probe::present(Kind::Unreadable));
}

// EMFILE and ENFILE are a full descriptor table; ENOENT and EIO are not.
void test_fd_exhausted()
{
  TEST_ASSERT_TRUE(fs_probe::fd_exhausted(EMFILE));
  TEST_ASSERT_TRUE(fs_probe::fd_exhausted(ENFILE));
  TEST_ASSERT_FALSE(fs_probe::fd_exhausted(ENOENT));
  TEST_ASSERT_FALSE(fs_probe::fd_exhausted(EIO));
  TEST_ASSERT_FALSE(fs_probe::fd_exhausted(0));
}

// "." and ".." are skipped by a directory walk; other names, also ones starting with a dot, are not.
void test_dot_entry()
{
  TEST_ASSERT_TRUE(fs_probe::dot_entry("."));
  TEST_ASSERT_TRUE(fs_probe::dot_entry(".."));
  TEST_ASSERT_FALSE(fs_probe::dot_entry("..."));
  TEST_ASSERT_FALSE(fs_probe::dot_entry(".hidden"));
  TEST_ASSERT_FALSE(fs_probe::dot_entry("MAIN.LUA"));
  TEST_ASSERT_FALSE(fs_probe::dot_entry(""));
  TEST_ASSERT_FALSE(fs_probe::dot_entry(nullptr));
}

// Socket lines of the descriptor dump are recognised; a LittleFS line and the header are not sockets.
void test_fd_dump_socket_line()
{
  TEST_ASSERT_TRUE(fs_probe::fd_dump_line_is_socket("(socket) - 0x19 -> 0x9"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_socket("(/fs) - 0x3 -> 0x0"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_socket("------------------------------------------------------"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_socket(""));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_socket("(sock"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_socket(nullptr));
}

// Descriptor lines are entries; the header lines and an empty line are not.
void test_fd_dump_entry_line()
{
  TEST_ASSERT_TRUE(fs_probe::fd_dump_line_is_entry("(/fs) - 0x3 -> 0x0"));
  TEST_ASSERT_TRUE(fs_probe::fd_dump_line_is_entry("(socket) - 0x19 -> 0x9"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_entry("<VFS Path Prefix>-<FD seen by App> -> <FD seen by driver>"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_entry("-----"));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_entry(""));
  TEST_ASSERT_FALSE(fs_probe::fd_dump_line_is_entry(nullptr));
}

// A fresh retry is not armed and never due.
void test_retry_fresh_not_due()
{
  ReadRetry r;
  TEST_ASSERT_FALSE(r.armed());
  TEST_ASSERT_FALSE(r.due(0));
  TEST_ASSERT_FALSE(r.due(0x90000000u));
}

// The first read error arms the retry: not due 1 ms before the delay, due at it and after it.
void test_retry_due_at_delay()
{
  ReadRetry r;
  r.on_load_start(false);
  TEST_ASSERT_TRUE(r.on_read_error(1000, kDelay));
  TEST_ASSERT_TRUE(r.armed());
  TEST_ASSERT_FALSE(r.due(1000 + kDelay - 1));
  TEST_ASSERT_TRUE(r.due(1000 + kDelay));
  TEST_ASSERT_TRUE(r.due(1000 + kDelay + 1));
}

// The retry load disarms it; a read error of the retry itself arms nothing (one retry per episode).
void test_retry_only_once()
{
  ReadRetry r;
  r.on_load_start(false);
  TEST_ASSERT_TRUE(r.on_read_error(0, kDelay));
  r.on_load_start(true);
  TEST_ASSERT_FALSE(r.armed());
  TEST_ASSERT_FALSE(r.on_read_error(kDelay, kDelay));
  TEST_ASSERT_FALSE(r.armed());
  TEST_ASSERT_FALSE(r.due(10 * kDelay));
}

// A load not started by the retry (upload, operator reload) begins a new episode: one retry allowed again.
void test_retry_new_episode()
{
  ReadRetry r;
  r.on_load_start(false);
  TEST_ASSERT_TRUE(r.on_read_error(0, kDelay));
  r.on_load_start(true);
  TEST_ASSERT_FALSE(r.on_read_error(1, kDelay));
  r.on_load_start(false);
  TEST_ASSERT_TRUE(r.on_read_error(5, kDelay));
  TEST_ASSERT_TRUE(r.due(5 + kDelay));
}

// A new load before the armed time disarms the pending retry.
void test_retry_disarmed_by_other_load()
{
  ReadRetry r;
  r.on_load_start(false);
  TEST_ASSERT_TRUE(r.on_read_error(0, kDelay));
  r.on_load_start(false);
  TEST_ASSERT_FALSE(r.armed());
  TEST_ASSERT_FALSE(r.due(kDelay));
}

// The due time is wrap-safe: armed shortly before the 32-bit wrap, due after it.
void test_retry_due_across_wrap()
{
  ReadRetry r;
  r.on_load_start(false);
  const std::uint32_t now = 0xFFFFFF00u;
  TEST_ASSERT_TRUE(r.on_read_error(now, kDelay));
  TEST_ASSERT_FALSE(r.due(0xFFFFFFFFu));
  TEST_ASSERT_FALSE(r.due(now + kDelay - 1));
  TEST_ASSERT_TRUE(r.due(now + kDelay));
}

// A file that exists and did not open is Failed, never Missing (Z-891).
void test_open_outcome_tri_state()
{
  TEST_ASSERT_TRUE(fs_probe::open_outcome(false, false) == fs_probe::FileRead::Missing);
  TEST_ASSERT_TRUE(fs_probe::open_outcome(true, false) == fs_probe::FileRead::Failed);
  TEST_ASSERT_TRUE(fs_probe::open_outcome(true, true) == fs_probe::FileRead::Ok);
}

// Limit of the attempt tests (the firmware passes cfg::kCluStorageReadAttempts).
constexpr std::uint8_t kAttempts = 3;

// Success on the first read: no retry, one read counted.
void test_attempts_success_on_first()
{
  ReadAttempts a(kAttempts);
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Ok));
  TEST_ASSERT_EQUAL_UINT8(1, a.made());
}

// Success on the second read after one failure.
void test_attempts_success_on_second()
{
  ReadAttempts a(kAttempts);
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Ok));
  TEST_ASSERT_EQUAL_UINT8(2, a.made());
}

// Success on the last allowed read after two failures.
void test_attempts_success_on_third()
{
  ReadAttempts a(kAttempts);
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Ok));
  TEST_ASSERT_EQUAL_UINT8(3, a.made());
}

// Failure on all reads: retries below the limit, none at it.
void test_attempts_failure_on_all()
{
  ReadAttempts a(kAttempts);
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_EQUAL_UINT8(1, a.made());
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_EQUAL_UINT8(2, a.made());
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_EQUAL_UINT8(3, a.made());
}

// Above the limit nothing retries and the count stays at the limit.
void test_attempts_above_limit()
{
  ReadAttempts a(kAttempts);
  a.retry_after(FileRead::Failed);
  a.retry_after(FileRead::Failed);
  a.retry_after(FileRead::Failed);
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_EQUAL_UINT8(3, a.made());
}

// A missing file is no read failure: no retry.
void test_attempts_missing_no_retry()
{
  ReadAttempts a(kAttempts);
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Missing));
  TEST_ASSERT_EQUAL_UINT8(1, a.made());
}

// After reset the full number of attempts is available again.
void test_attempts_reset()
{
  ReadAttempts a(kAttempts);
  a.retry_after(FileRead::Failed);
  a.retry_after(FileRead::Failed);
  a.retry_after(FileRead::Failed);
  a.reset();
  TEST_ASSERT_EQUAL_UINT8(0, a.made());
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_TRUE(a.retry_after(FileRead::Failed));
  TEST_ASSERT_FALSE(a.retry_after(FileRead::Failed));
}

// A short chunk is a failed read only below the file size.
void test_read_cut_short_boundaries()
{
  TEST_ASSERT_TRUE(fs_probe::read_cut_short(10, 0, 9, 10));
  TEST_ASSERT_FALSE(fs_probe::read_cut_short(10, 0, 10, 10));
  TEST_ASSERT_FALSE(fs_probe::read_cut_short(10, 0, 11, 10));
  TEST_ASSERT_FALSE(fs_probe::read_cut_short(10, 10, 5, 10));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_enoent_is_missing);
  RUN_TEST(test_enotdir_is_missing);
  RUN_TEST(test_other_errors_are_unreadable);
  RUN_TEST(test_classify_mode);
  RUN_TEST(test_present);
  RUN_TEST(test_fd_exhausted);
  RUN_TEST(test_dot_entry);
  RUN_TEST(test_fd_dump_socket_line);
  RUN_TEST(test_fd_dump_entry_line);
  RUN_TEST(test_retry_fresh_not_due);
  RUN_TEST(test_retry_due_at_delay);
  RUN_TEST(test_retry_only_once);
  RUN_TEST(test_open_outcome_tri_state);
  RUN_TEST(test_retry_new_episode);
  RUN_TEST(test_retry_disarmed_by_other_load);
  RUN_TEST(test_retry_due_across_wrap);
  RUN_TEST(test_attempts_success_on_first);
  RUN_TEST(test_attempts_success_on_second);
  RUN_TEST(test_attempts_success_on_third);
  RUN_TEST(test_attempts_failure_on_all);
  RUN_TEST(test_attempts_above_limit);
  RUN_TEST(test_attempts_missing_no_retry);
  RUN_TEST(test_attempts_reset);
  RUN_TEST(test_read_cut_short_boundaries);
  return UNITY_END();
}
