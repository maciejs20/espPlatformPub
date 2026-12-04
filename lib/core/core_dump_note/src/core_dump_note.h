#pragma once

// App ELF SHA-256 of a core dump stored in flash, read from its ESP_CORE_DUMP_INFO ELF note: the fallback when
// esp_core_dump_get_summary() refuses the dump (an older format, e.g. a factory demo's dump of format 0x0100).
// Layout (ESP-IDF 5.5.4, components/espcoredump): a format header (include_core_dump/esp_core_dump_types.h:142,
// 20 bytes up to format 0x0100, 24 bytes with chip_rev from 0x0102), then an ELF32 core file whose PT_NOTE segments
// hold the note "ESP_CORE_DUMP_INFO" of type 8266 (src/core_dump_elf.c:31, :721) with the descriptor
// { uint32_t version; char app_elf_sha256[66]; } (src/core_dump_elf.c:68-71), the SHA as a NUL-terminated hex string.
// Pure logic: the caller reads the bytes (flash partition, test buffer) through a callback.  No state: any thread.

#include <cstddef>
#include <cstdint>

namespace core_dump_note
{

// Reads `len` bytes at `offset` of the stored dump into `dst`; false on a read error.  `ctx` is the caller's.
using ReadFn = bool (*)(void *ctx, std::uint32_t offset, void *dst, std::uint32_t len);

// The stored dump: `size` bytes readable through `read` (offsets 0..size-1, the format header first).
struct Source
{
  ReadFn read;
  void *ctx;
  std::uint32_t size;
};

// Copies the app ELF SHA (hex characters, cut to cap - 1) of the dump's ESP_CORE_DUMP_INFO note into `out` and
// returns true.  False, with `out` empty when cap > 0, when the format is not an ELF dump of a known header size, the
// ELF or a program header lies outside `size`, no PT_NOTE segment holds a well-formed note of that name, the SHA is
// empty or not hex, or a read fails.  Every read is at most 76 bytes and stays inside `size`; the walk is bounded by
// kMaxSegments program headers and kMaxNotes notes.
bool app_sha(const Source &src, char *out, std::size_t cap);

// Bounds of the walk (a corrupt dump cannot make it long).
inline constexpr std::uint16_t kMaxSegments = 64;
inline constexpr std::uint16_t kMaxNotes = 256;

} // namespace core_dump_note
