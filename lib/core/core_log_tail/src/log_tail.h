#pragma once

// Log tail across a software restart (Z-881).  The log ring lives in PSRAM and is lost at every restart, so a
// project that did not load after an OTA left no trace.  Before a software restart the firmware copies the last log
// lines into a small region of RTC memory (kept by a restart, not by a power loss) and replays them at the next boot
// as "previous boot:" lines.  This library is the region format: a header with a CRC-32 and a circular text area of
// '\n'-ended lines; a new line drops the oldest whole lines until it fits, a line longer than the area is cut to
// the area.  Region contents after a power-on are random, so a reader trusts it only when valid() holds.
//
// Pure logic, no shared state of its own: the caller owns the region (written by the restart path, read and
// cleared once at boot).

#include <cstddef>
#include <cstdint>

namespace log_tail
{

// Marks a written region ("LTT1"); anything else is not a tail.
inline constexpr std::uint32_t kMagic = 0x4C545431u;

// Region header (placed before the text area).  `crc` covers every field below it and the `cap` text bytes.
struct Header
{
  std::uint32_t magic;
  std::uint32_t crc;
  std::uint16_t start; // offset of the oldest byte in the text area
  std::uint16_t used;  // bytes of whole lines, each ended by '\n'
  std::uint16_t lines; // number of lines
  std::uint8_t reason; // restart reason code of the writer (the firmware's RestartReason)
  std::uint8_t reserved;
};

// CRC-32 (IEEE 802.3, reflected, init and final xor 0xFFFFFFFF) of `len` bytes, continued from `crc` (0 to start);
// the same as core_crc::crc32 (lib/core/core_crc), which it calls.
std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t len);

// Empties the region: no lines, magic cleared (valid() is false until seal()).
void clear(Header &h);

// Appends `line` (`len` bytes; a '\n' inside becomes a space, one '\n' ends it) to the text area of `cap` bytes
// (2..65535): a line longer than cap - 1 is cut to cap - 1 bytes, then the oldest whole lines are dropped until it
// fits.  A header with offsets outside the area (random contents) is cleared first.  Does not seal.
void append(Header &h, char *text, std::size_t cap, const char *line, std::size_t len);

// Sets `reason`, the magic and the CRC: the region is valid afterwards.
void seal(Header &h, const char *text, std::size_t cap, std::uint8_t reason);

// True when the region holds a sealed tail: magic, consistent offsets for `cap` and a matching CRC.
bool valid(const Header &h, const char *text, std::size_t cap);

// True when the boot should replay the region: it is valid() and the reset was not a power-on (`power_on`: power
// applied or brown-out, after which RTC memory holds no tail of this firmware even if bits happen to match).
bool should_replay(const Header &h, const char *text, std::size_t cap, bool power_on);

// Copies the line at logical offset `pos` (0 = oldest) into `out` (NUL-ended, cut to out_cap - 1) without its '\n'
// and advances `pos` past it.  False at the end of the tail (pos >= used) or for out_cap 0.
bool next_line(const Header &h, const char *text, std::size_t cap, std::size_t &pos, char *out, std::size_t out_cap);

} // namespace log_tail
