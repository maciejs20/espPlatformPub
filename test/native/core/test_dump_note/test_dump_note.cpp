// Native tests of core_dump_note::app_sha (lib/core/core_dump_note): the app ELF SHA from the ESP_CORE_DUMP_INFO
// note of a stored core dump, on synthetic dumps built here (format header + ELF32 + notes).
// Run: pio test -e native -f native/core/test_dump_note

#include <unity.h>

#include <cstring>
#include <vector>

#include "core_dump_note.h"

using core_dump_note::Source;

namespace
{

constexpr const char *kSha = "4cde663117ada70a5f0c2b1e9d8a7f6e5d4c3b2a19087f6e5d4c3b2a19087f6e";

// Dump bytes of the current test and the reads seen.
std::vector<std::uint8_t> s_dump;
unsigned s_reads;
bool s_fail_reads;

// Appends `v` little-endian in `n` bytes.
void put(std::vector<std::uint8_t> &b, std::uint32_t v, unsigned n)
{
  for (unsigned i = 0; i < n; ++i)
  {
    b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
  }
}

// Appends `n` bytes of `s` (zero padded).
void put_str(std::vector<std::uint8_t> &b, const char *s, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    b.push_back(i < std::strlen(s) ? static_cast<std::uint8_t>(s[i]) : 0);
  }
}

// One ELF note: name (namesz as given, name padded to 4), type, descriptor = version word + 66-byte SHA string.
void put_note(std::vector<std::uint8_t> &b, const char *name, std::uint32_t namesz, std::uint32_t type, const char *sha)
{
  put(b, namesz, 4);
  put(b, namesz == 20 ? 72 : 4 + 66, 4);
  put(b, type, 4);
  put_str(b, name, (namesz + 3) / 4 * 4);
  put(b, 0x0102, 4);
  put_str(b, sha, 68); // 66 bytes + 2 padding
}

// Options of a synthetic dump.
struct Spec
{
  std::uint32_t version = 0x00000102;
  bool with_info = true;
  std::uint32_t info_namesz = 19;
  const char *sha = kSha;
};

// A dump: format header (20 bytes for 0x..0100, else 24), ELF header, a PT_LOAD and a PT_NOTE program header, then
// the note segment (a CORE note first, the ESP_CORE_DUMP_INFO note after it), then the 4-byte checksum.
std::vector<std::uint8_t> make_dump(const Spec &spec)
{
  std::vector<std::uint8_t> notes;
  put_note(notes, "CORE", 5, 1, "00");
  if (spec.with_info)
  {
    put_note(notes, "ESP_CORE_DUMP_INFO", spec.info_namesz, 8266, spec.sha);
  }
  const std::uint32_t ph_off = 52;
  const std::uint32_t note_off = ph_off + 2 * 32;
  std::vector<std::uint8_t> b;
  put(b, 0, 4); // data_len (not read)
  put(b, spec.version, 4);
  put(b, 3, 4);
  put(b, 0x154, 4);
  put(b, 2, 4);
  if ((spec.version & 0xFFFFu) != 0x0100u)
  {
    put(b, 0, 4); // chip_rev
  }
  const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 1, 1, 1};
  b.insert(b.end(), ident, ident + 16);
  put(b, 4, 2);       // e_type ET_CORE
  put(b, 94, 2);      // e_machine Xtensa
  put(b, 1, 4);       // e_version
  put(b, 0, 4);       // e_entry
  put(b, ph_off, 4);  // e_phoff
  put(b, 0, 4);       // e_shoff
  put(b, 0, 4);       // e_flags
  put(b, 52, 2);      // e_ehsize
  put(b, 32, 2);      // e_phentsize
  put(b, 2, 2);       // e_phnum
  put(b, 0, 6);       // e_shentsize, e_shnum, e_shstrndx
  const std::uint32_t load[8] = {1, 0, 0x3FC80000, 0x3FC80000, 0, 0, 6, 0};
  for (std::uint32_t w : load)
  {
    put(b, w, 4);
  }
  const std::uint32_t note[8] = {4, note_off, 0, 0, static_cast<std::uint32_t>(notes.size()), 0, 0, 0};
  for (std::uint32_t w : note)
  {
    put(b, w, 4);
  }
  b.insert(b.end(), notes.begin(), notes.end());
  put(b, 0xDEADBEEF, 4);
  return b;
}

// Read callback over s_dump.
bool read_dump(void *, std::uint32_t offset, void *dst, std::uint32_t len)
{
  ++s_reads;
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(s_dump.size(), static_cast<std::uint64_t>(offset) + len);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(76, len);
  if (s_fail_reads)
  {
    return false;
  }
  std::memcpy(dst, s_dump.data() + offset, len);
  return true;
}

// app_sha over s_dump (whole size or `size`) into `out`.
bool run(char *out, std::size_t cap, std::size_t size)
{
  const Source src{read_dump, nullptr, static_cast<std::uint32_t>(size)};
  return core_dump_note::app_sha(src, out, cap);
}

bool run(char *out, std::size_t cap)
{
  return run(out, cap, s_dump.size());
}

} // namespace

// Resets the dump and the read counters.
void setUp()
{
  s_dump.clear();
  s_reads = 0;
  s_fail_reads = false;
}

// Nothing to release.
void tearDown() {}

// Format 0x0100 (chip 9) with its 20-byte header: the SHA of the note (the factory demo dump case).
void test_legacy_format_gives_sha()
{
  Spec spec;
  spec.version = 0x00090100;
  s_dump = make_dump(spec);
  char out[67] = "x";
  TEST_ASSERT_TRUE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(kSha, out);
}

// Format 0x0100 as an older writer stores the note: namesz 20 (padding counted), descsz 72.
void test_legacy_padded_name_size_gives_sha()
{
  Spec spec;
  spec.version = 0x00090100;
  spec.info_namesz = 20;
  s_dump = make_dump(spec);
  char out[67] = {};
  TEST_ASSERT_TRUE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(kSha, out);
}

// Format 0x0102 with the 24-byte header: the SHA of the note.
void test_current_format_gives_sha()
{
  s_dump = make_dump(Spec{});
  char out[67] = {};
  TEST_ASSERT_TRUE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(kSha, out);
}

// Format 0x0103 (SHA checksum) also has the 24-byte header.
void test_sha256_format_gives_sha()
{
  Spec spec;
  spec.version = 0x00090103;
  s_dump = make_dump(spec);
  char out[67] = {};
  TEST_ASSERT_TRUE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(kSha, out);
}

// The SHA is cut to cap - 1 characters (the supervisor keeps 9).
void test_sha_cut_to_cap()
{
  s_dump = make_dump(Spec{});
  char out[10] = {};
  TEST_ASSERT_TRUE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("4cde66311", out);
}

// No ESP_CORE_DUMP_INFO note: no SHA, out empty.
void test_missing_note_gives_none()
{
  Spec spec;
  spec.with_info = false;
  s_dump = make_dump(spec);
  char out[67] = "x";
  TEST_ASSERT_FALSE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// A dump cut inside the note segment, inside the program headers, inside the format header: no SHA, no read past
// the size (read_dump asserts it).
void test_truncated_gives_none()
{
  s_dump = make_dump(Spec{});
  const std::size_t sizes[] = {s_dump.size() - 60, 24 + 52 + 40, 24 + 30, 6, 0};
  for (std::size_t size : sizes)
  {
    char out[67] = "x";
    TEST_ASSERT_FALSE(run(out, sizeof out, size));
    TEST_ASSERT_EQUAL_STRING("", out);
  }
}

// A name size other than 19 or 20 for the info note: not taken; a huge one ends the segment walk.
void test_bad_name_size_gives_none()
{
  for (std::uint32_t namesz : {18u, 21u, 24u, 0x7FFFFFF0u})
  {
    Spec spec;
    spec.info_namesz = namesz;
    s_dump = make_dump(spec);
    char out[67] = "x";
    TEST_ASSERT_FALSE(run(out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("", out);
  }
}

// An unknown format word (binary dump 0x0003, garbage) or a non-ELF body: no SHA.
void test_unknown_format_gives_none()
{
  Spec spec;
  spec.version = 0x00090003;
  s_dump = make_dump(spec);
  char out[67] = {};
  TEST_ASSERT_FALSE(run(out, sizeof out));
  s_dump = make_dump(Spec{});
  s_dump[24] = 0; // ELF magic broken
  TEST_ASSERT_FALSE(run(out, sizeof out));
  s_dump = make_dump(Spec{});
  s_dump[24 + 4] = 2; // ELF64
  TEST_ASSERT_FALSE(run(out, sizeof out));
  s_dump = make_dump(Spec{});
  s_dump[24 + 42] = 56; // other program header size
  TEST_ASSERT_FALSE(run(out, sizeof out));
  s_dump = make_dump(Spec{});
  s_dump[24 + 44] = 65; // more program headers than kMaxSegments
  TEST_ASSERT_FALSE(run(out, sizeof out));
}

// A SHA field that is empty, not hex, or has no terminator: no SHA.
void test_bad_sha_text_gives_none()
{
  const char *bad[] = {"", "4cde66zz", "4cde663117ada70a5f0c2b1e9d8a7f6e5d4c3b2a19087f6e5d4c3b2a19087f6e00"};
  for (const char *sha : bad)
  {
    Spec spec;
    spec.sha = sha;
    s_dump = make_dump(spec);
    char out[67] = "x";
    TEST_ASSERT_FALSE(run(out, sizeof out));
  }
}

// A failing read, a null callback, a null or empty output: false.
void test_read_error_and_bad_arguments()
{
  s_dump = make_dump(Spec{});
  char out[67] = "x";
  s_fail_reads = true;
  TEST_ASSERT_FALSE(run(out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  s_fail_reads = false;
  TEST_ASSERT_FALSE(run(nullptr, sizeof out));
  TEST_ASSERT_FALSE(run(out, 0));
  const Source none{nullptr, nullptr, static_cast<std::uint32_t>(s_dump.size())};
  TEST_ASSERT_FALSE(core_dump_note::app_sha(none, out, sizeof out));
}

// Runs every test of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_legacy_format_gives_sha);
  RUN_TEST(test_legacy_padded_name_size_gives_sha);
  RUN_TEST(test_current_format_gives_sha);
  RUN_TEST(test_sha256_format_gives_sha);
  RUN_TEST(test_sha_cut_to_cap);
  RUN_TEST(test_missing_note_gives_none);
  RUN_TEST(test_truncated_gives_none);
  RUN_TEST(test_bad_name_size_gives_none);
  RUN_TEST(test_unknown_format_gives_none);
  RUN_TEST(test_bad_sha_text_gives_none);
  RUN_TEST(test_read_error_and_bad_arguments);
  return UNITY_END();
}
