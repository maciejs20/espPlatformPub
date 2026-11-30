// Tests of lib/core/core_file_replace on the host file system: replace, failures leave the target and no temp file,
// leftover temp recovery, path limits.
// Run: pio test -e native -f native/core/test_file_replace
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <file_replace.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unity.h>

namespace
{

// Temp directory of the current test and the target path in it.
char s_dir[64];
std::string s_path;
std::string s_tmp;

// Whole content of `path`, or "<missing>".
std::string read_file(const std::string &path)
{
  std::FILE *f = std::fopen(path.c_str(), "rb");
  if (f == nullptr)
  {
    return "<missing>";
  }
  std::string out;
  char buf[64];
  std::size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
  {
    out.append(buf, n);
  }
  std::fclose(f);
  return out;
}

// Writes `text` to `path` directly (test setup).
void put_file(const std::string &path, const char *text)
{
  std::FILE *f = std::fopen(path.c_str(), "wb");
  TEST_ASSERT_NOT_NULL(f);
  std::fputs(text, f);
  std::fclose(f);
}

} // namespace

// Fresh temp directory per test.
void setUp()
{
  std::strcpy(s_dir, "/tmp/file_replace_XXXXXX");
  TEST_ASSERT_NOT_NULL(mkdtemp(s_dir));
  s_path = std::string(s_dir) + "/data.json";
  s_tmp = s_path + file_replace::kTempSuffix;
}

// Removes what a test left and the directory.
void tearDown()
{
  std::remove(s_tmp.c_str());
  std::remove(s_path.c_str());
  rmdir(s_dir);
}

// A new file is created with exactly the data and no temp file stays.
void test_creates_file()
{
  TEST_ASSERT_EQUAL(file_replace::Result::Ok, file_replace::write_replace(s_path.c_str(), "abc", 3));
  TEST_ASSERT_EQUAL_STRING("abc", read_file(s_path).c_str());
  TEST_ASSERT_EQUAL_STRING("<missing>", read_file(s_tmp).c_str());
}

// An existing file is replaced whole, also by a shorter and by an empty content.
void test_replaces_file()
{
  put_file(s_path, "old content");
  TEST_ASSERT_EQUAL(file_replace::Result::Ok, file_replace::write_replace(s_path.c_str(), "new", 3));
  TEST_ASSERT_EQUAL_STRING("new", read_file(s_path).c_str());
  TEST_ASSERT_EQUAL(file_replace::Result::Ok, file_replace::write_replace(s_path.c_str(), nullptr, 0));
  TEST_ASSERT_EQUAL_STRING("", read_file(s_path).c_str());
}

// A temp file that cannot be created (missing directory) fails with Open.
void test_open_failure()
{
  const std::string bad = std::string(s_dir) + "/no/such.json";
  TEST_ASSERT_EQUAL(file_replace::Result::Open, file_replace::write_replace(bad.c_str(), "a", 1));
}

// A write error (the temp name links to /dev/full: ENOSPC at the flush) fails with Write, keeps the target and removes
// the temp name.
void test_write_failure()
{
  if (access("/dev/full", W_OK) != 0)
  {
    TEST_IGNORE_MESSAGE("/dev/full missing");
  }
  put_file(s_path, "old");
  TEST_ASSERT_EQUAL_INT(0, symlink("/dev/full", s_tmp.c_str()));
  TEST_ASSERT_EQUAL(file_replace::Result::Write, file_replace::write_replace(s_path.c_str(), "new", 3));
  TEST_ASSERT_EQUAL_STRING("old", read_file(s_path).c_str());
  TEST_ASSERT_EQUAL_INT(-1, access(s_tmp.c_str(), F_OK));
}

// A rename onto a directory fails with Rename; the temp file is removed.
void test_rename_failure()
{
  const std::string dir_target = std::string(s_dir) + "/sub";
  TEST_ASSERT_EQUAL_INT(0, mkdir(dir_target.c_str(), 0700));
  const std::string sub_file = dir_target + "/keep";
  put_file(sub_file, "x");
  TEST_ASSERT_EQUAL(file_replace::Result::Rename, file_replace::write_replace(dir_target.c_str(), "a", 1));
  TEST_ASSERT_EQUAL_STRING("<missing>", read_file(dir_target + file_replace::kTempSuffix).c_str());
  std::remove(sub_file.c_str());
  rmdir(dir_target.c_str());
}

// Bad arguments: nullptr, empty, too long a path, nullptr data with a length.
void test_bad_args()
{
  TEST_ASSERT_EQUAL(file_replace::Result::BadArgs, file_replace::write_replace(nullptr, "a", 1));
  TEST_ASSERT_EQUAL(file_replace::Result::BadArgs, file_replace::write_replace("", "a", 1));
  TEST_ASSERT_EQUAL(file_replace::Result::BadArgs, file_replace::write_replace(s_path.c_str(), nullptr, 1));
  // Longest accepted path: with ".tmp" and the NUL it fills kPathMax exactly.
  const std::string base = std::string(s_dir) + "/";
  const std::size_t name_len = file_replace::kPathMax - sizeof file_replace::kTempSuffix - base.size();
  const std::string at_limit = base + std::string(name_len, 'a');
  const std::string over = at_limit + "a";
  TEST_ASSERT_EQUAL(file_replace::Result::BadArgs, file_replace::write_replace(over.c_str(), "a", 1));
  TEST_ASSERT_EQUAL(file_replace::Result::Ok, file_replace::write_replace(at_limit.c_str(), "a", 1));
  std::remove(at_limit.c_str());
}

// A leftover temp file is removed and the target kept; a second call finds none.
void test_recover_temp()
{
  put_file(s_path, "good");
  put_file(s_tmp, "go");
  TEST_ASSERT_EQUAL(file_replace::Recovery::Removed, file_replace::recover_temp(s_path.c_str()));
  TEST_ASSERT_EQUAL_STRING("<missing>", read_file(s_tmp).c_str());
  TEST_ASSERT_EQUAL_STRING("good", read_file(s_path).c_str());
  TEST_ASSERT_EQUAL(file_replace::Recovery::None, file_replace::recover_temp(s_path.c_str()));
  TEST_ASSERT_EQUAL(file_replace::Recovery::Failed, file_replace::recover_temp(nullptr));
}

// Every result has its log name.
void test_result_names()
{
  TEST_ASSERT_EQUAL_STRING("ok", file_replace::result_name(file_replace::Result::Ok));
  TEST_ASSERT_EQUAL_STRING("bad args", file_replace::result_name(file_replace::Result::BadArgs));
  TEST_ASSERT_EQUAL_STRING("open", file_replace::result_name(file_replace::Result::Open));
  TEST_ASSERT_EQUAL_STRING("write", file_replace::result_name(file_replace::Result::Write));
  TEST_ASSERT_EQUAL_STRING("close", file_replace::result_name(file_replace::Result::Close));
  TEST_ASSERT_EQUAL_STRING("rename", file_replace::result_name(file_replace::Result::Rename));
  TEST_ASSERT_EQUAL_STRING("?", file_replace::result_name(static_cast<file_replace::Result>(99)));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_creates_file);
  RUN_TEST(test_replaces_file);
  RUN_TEST(test_open_failure);
  RUN_TEST(test_write_failure);
  RUN_TEST(test_rename_failure);
  RUN_TEST(test_bad_args);
  RUN_TEST(test_recover_temp);
  RUN_TEST(test_result_names);
  return UNITY_END();
}
