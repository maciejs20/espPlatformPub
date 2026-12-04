// ESP_CORE_DUMP_INFO note reader (core_dump_note.h).  Pure functions, any thread.

#include "core_dump_note.h"

#include <cstring>

namespace core_dump_note
{

namespace
{

// Format header sizes: core_dump_header_t without chip_rev (format 0x0100) and with it (0x0102, 0x0103).
constexpr std::uint32_t kHeaderLegacy = 20;
constexpr std::uint32_t kHeaderCurrent = 24;
// Low 16 bits of the header's version word (COREDUMP_VERSION_MAKE: chip id << 16 | major << 8 | minor).
constexpr std::uint16_t kVersionElfLegacy = 0x0100;
constexpr std::uint16_t kVersionElfCrc32 = 0x0102;
constexpr std::uint16_t kVersionElfSha256 = 0x0103;
// ELF32 facts (System V ABI): header size, field offsets, program header size, PT_NOTE, note header size.
constexpr std::uint32_t kElfHeader = 52;
constexpr std::uint32_t kPhOffField = 28;
constexpr std::uint32_t kPhEntSizeField = 42;
constexpr std::uint32_t kPhNumField = 44;
constexpr std::uint32_t kPhdr = 32;
constexpr std::uint32_t kPtNote = 4;
constexpr std::uint32_t kNoteHeader = 12;
// The note (src/core_dump_elf.c:31, :721): name with its NUL, type, descriptor = version word + 66-byte SHA string.
constexpr char kNoteName[] = "ESP_CORE_DUMP_INFO";
constexpr std::uint32_t kNoteType = 8266;
constexpr std::uint32_t kShaField = 66;
constexpr std::uint32_t kDescMin = 4 + 1;

// Little-endian 16- and 32-bit words at `p`.
std::uint16_t le16(const std::uint8_t *p)
{
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t le32(const std::uint8_t *p)
{
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Size rounded up to 4 bytes (ELF note padding); 64-bit so a huge field cannot wrap.
std::uint64_t align4(std::uint32_t n)
{
  return (static_cast<std::uint64_t>(n) + 3) / 4 * 4;
}

// Reads `len` bytes at `off` when the range lies inside the dump; false otherwise or on a read error.
bool read_in(const Source &src, std::uint64_t off, void *dst, std::uint32_t len)
{
  if (off + len > src.size)
  {
    return false;
  }
  return src.read(src.ctx, static_cast<std::uint32_t>(off), dst, len);
}

// Offset of the ELF file in the dump from the format header's version word; 0 for an unknown format.
std::uint32_t elf_start(const Source &src)
{
  std::uint8_t head[8];
  if (!read_in(src, 0, head, sizeof head))
  {
    return 0;
  }
  const std::uint16_t format = static_cast<std::uint16_t>(le32(head + 4) & 0xFFFFu);
  if (format == kVersionElfLegacy)
  {
    return kHeaderLegacy;
  }
  return (format == kVersionElfCrc32 || format == kVersionElfSha256) ? kHeaderCurrent : 0;
}

// Copies the SHA string of a note descriptor (`desc_len` bytes at `off`) into `out`: hex characters up to the NUL.
bool copy_sha(const Source &src, std::uint64_t off, std::uint32_t desc_len, char *out, std::size_t cap)
{
  char sha[kShaField + 1] = {};
  const std::uint32_t len = desc_len - 4 < kShaField ? desc_len - 4 : kShaField;
  if (!read_in(src, off + 4, sha, len))
  {
    return false;
  }
  std::size_t n = 0;
  while (n < len && sha[n] != '\0')
  {
    const char c = sha[n];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
    {
      return false;
    }
    ++n;
  }
  if (n == 0 || n == len)
  {
    return false; // empty, or no terminator inside the field
  }
  const std::size_t keep = n < cap - 1 ? n : cap - 1;
  std::memcpy(out, sha, keep);
  out[keep] = '\0';
  return true;
}

// Walks the notes of one PT_NOTE segment (`len` bytes at `off`); true when the ESP_CORE_DUMP_INFO note gave the SHA.
// `budget` counts the notes left over the whole dump.
bool scan_segment(const Source &src, std::uint64_t off, std::uint64_t len, std::uint16_t &budget, char *out,
                  std::size_t cap)
{
  const std::uint64_t end = off + len;
  while (off + kNoteHeader <= end && budget > 0)
  {
    --budget;
    std::uint8_t hdr[kNoteHeader];
    if (!read_in(src, off, hdr, sizeof hdr))
    {
      return false;
    }
    const std::uint32_t namesz = le32(hdr);
    const std::uint32_t descsz = le32(hdr + 4);
    const std::uint64_t name_off = off + kNoteHeader;
    const std::uint64_t desc_off = name_off + align4(namesz);
    const std::uint64_t next = desc_off + align4(descsz);
    if (next > end)
    {
      return false; // a size field points past the segment: the rest cannot be trusted
    }
    // namesz is the name with its NUL (19, current writer) or with the padding counted (20, older dumps).
    const bool name_size_ok = namesz == sizeof kNoteName || namesz == align4(sizeof kNoteName);
    if (name_size_ok && le32(hdr + 8) == kNoteType && descsz >= kDescMin)
    {
      char name[sizeof kNoteName];
      if (read_in(src, name_off, name, sizeof name) && std::memcmp(name, kNoteName, sizeof name) == 0)
      {
        return copy_sha(src, desc_off, descsz, out, cap);
      }
    }
    off = next;
  }
  return false;
}

// Program header table of the ELF at `elf`: offset (relative to the dump) and entry count; false when the ELF
// header is not a little-endian ELF32 with 32-byte program headers.
bool program_headers(const Source &src, std::uint32_t elf, std::uint64_t &ph_off, std::uint16_t &ph_num)
{
  std::uint8_t eh[kElfHeader];
  if (!read_in(src, elf, eh, sizeof eh))
  {
    return false;
  }
  const bool elf32_le = eh[0] == 0x7F && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F' && eh[4] == 1 && eh[5] == 1;
  if (!elf32_le || le16(eh + kPhEntSizeField) != kPhdr)
  {
    return false;
  }
  ph_off = static_cast<std::uint64_t>(elf) + le32(eh + kPhOffField);
  ph_num = le16(eh + kPhNumField);
  return ph_num <= kMaxSegments;
}

} // namespace

// Format header, ELF header, program headers, then the notes of each PT_NOTE segment until the info note.
bool app_sha(const Source &src, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0 || src.read == nullptr)
  {
    return false;
  }
  out[0] = '\0';
  const std::uint32_t elf = elf_start(src);
  std::uint64_t ph_off = 0;
  std::uint16_t ph_num = 0;
  if (elf == 0 || !program_headers(src, elf, ph_off, ph_num))
  {
    return false;
  }
  std::uint16_t budget = kMaxNotes;
  for (std::uint16_t i = 0; i < ph_num; ++i)
  {
    std::uint8_t ph[kPhdr];
    if (!read_in(src, ph_off + static_cast<std::uint64_t>(i) * kPhdr, ph, sizeof ph))
    {
      return false;
    }
    if (le32(ph) == kPtNote &&
        scan_segment(src, static_cast<std::uint64_t>(elf) + le32(ph + 4), le32(ph + 16), budget, out, cap))
    {
      return true;
    }
  }
  out[0] = '\0';
  return false;
}

} // namespace core_dump_note
