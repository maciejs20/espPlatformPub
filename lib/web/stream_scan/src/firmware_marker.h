#pragma once

// Firmware image marker of this project: "#FW:TOUCH-PANEL:board=<id>;variant=<v>;chip=<c>#" (0.3.6 on; the older
// vendor-named prefix of images up to 0.3.5 is no longer read since 0.9.24, op. 2026-11-05: the trademark word
// leaves every image).  build() makes it at compile time from the board spec (src/core/build_info.cpp keeps it in every
// image); Reader finds it in an uploaded image fed in chunks of any length (POST /api/ota) and parses its tail;
// judge() decides whether the image is for the running board and variant.  The legacy tail "WS-ESP32S3-LCD43"
// (images up to 0.2.34) counts as board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3.
//
// Pure logic, tested natively (test/native/web/test_stream_scanner).  A Reader belongs to one task.

#include <array>
#include <cstddef>
#include <cstdint>

namespace fwmarker
{

// Start of the marker written by build().
inline constexpr char kPrefix[] = "#FW:TOUCH-PANEL:";
constexpr size_t kPrefixLen = sizeof kPrefix - 1;
// Tail of the images up to 0.2.34 and what it stands for.
inline constexpr char kLegacyTail[] = "WS-ESP32S3-LCD43";
inline constexpr char kLegacyBoard[] = "waveshare-s3-lcd43";
inline constexpr char kLegacyVariant[] = "n16r8";
inline constexpr char kLegacyChip[] = "esp32s3";
// Longest tail read after the prefix (a longer run of tail characters is not a marker).
constexpr size_t kTailMax = 96;
// Field sizes of a parsed identity (with the NUL).
constexpr size_t kBoardMax = 40;
constexpr size_t kVariantMax = 24;
constexpr size_t kChipMax = 16;

// Length of a C string at compile time.
constexpr size_t text_len(const char *s)
{
  size_t n = 0;
  while (s[n] != '\0')
  {
    ++n;
  }
  return n;
}

// Size (with the NUL) of the marker of `board`, `variant`, `chip`.
constexpr size_t marker_size(const char *board, const char *variant, const char *chip)
{
  return kPrefixLen + text_len("board=") + text_len(board) + text_len(";variant=") + text_len(variant) +
         text_len(";chip=") + text_len(chip) + 2;
}

// The marker text of `board`, `variant`, `chip`, NUL-terminated; N must be marker_size() of the same arguments.
template <size_t N> constexpr std::array<char, N> build(const char *board, const char *variant, const char *chip)
{
  std::array<char, N> out{};
  size_t pos = 0;
  const char *parts[] = { kPrefix, "board=", board, ";variant=", variant, ";chip=", chip, "#" };
  for (const char *part : parts)
  {
    for (size_t i = 0; part[i] != '\0' && pos + 1 < N; ++i)
    {
      out[pos++] = part[i];
    }
  }
  out[pos] = '\0';
  return out;
}

// Board, variant and chip named by a marker.
struct Identity
{
  char board[kBoardMax] = {};
  char variant[kVariantMax] = {};
  char chip[kChipMax] = {};
};

// Parses a marker tail (the text between the prefix and the closing '#', without them): the legacy tail or
// "board=<id>;variant=<v>;chip=<c>" (keys in any order, each once).  false when board or variant is missing or a
// value does not fit; `out` is then cleared.
bool parse_tail(const char *tail, size_t len, Identity &out);

// Finds the first well-formed marker in a stream fed in chunks.  A prefix followed by bytes that cannot be a tail
// (another character, no '#' within kTailMax, a tail parse_tail() refuses) is skipped and the search goes on.
class Reader
{
public:
  // Feeds the next `n` bytes of the stream; does nothing once a marker was found.
  void feed(const void *chunk, size_t n);
  // True once a marker was found; identity() then holds it.
  bool found() const { return found_; }
  const Identity &identity() const { return identity_; }

private:
  // Takes one byte of the stream.
  void take(char c);
  // Leaves the tail and restarts prefix matching (see the .cpp).
  void restart(size_t matched);

  bool found_ = false;
  // Bytes of kPrefix matched so far; in_tail_ once it matched completely.
  size_t matched_ = 0;
  bool in_tail_ = false;
  char tail_[kTailMax] = {};
  size_t tail_len_ = 0;
  Identity identity_{};
};

// Decision of the OTA check.
enum class Verdict : uint8_t
{
  Missing,    // no marker: not an image of this project (refused unless forced)
  Match,      // same board and variant as the running firmware
  OtherBoard, // another board or variant: always refused
};

// Verdict for a reader at the end of the image against the running `board` and `variant`.
Verdict judge(const Reader &reader, const char *board, const char *variant);

// Polish refusal text of an image for another board:
// "Obraz dla innej płytki (<board> <variant>) – ta płytka: <board> <variant>".  false when it does not fit.
bool format_other_board(const Identity &image, const char *board, const char *variant, char *out, size_t cap);

} // namespace fwmarker
