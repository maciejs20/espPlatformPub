#pragma once

// Base64 of RFC 4648 section 4: standard alphabet A-Z a-z 0-9 + /, '=' padding to a multiple of 4 characters, no
// line breaks. Caller buffers, no heap. Part of lib/core/core_text. Pure functions, no state: any thread.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core_text
{

// Characters of the encoding of `len` bytes (without a terminator): 4 per started group of 3 bytes.
constexpr std::size_t base64_encoded_len(std::size_t len)
{
  return (len + 2) / 3 * 4;
}

// Most bytes the decoding of `text_len` characters can give (padding not yet subtracted): 3 per group of 4.
constexpr std::size_t base64_decoded_max(std::size_t text_len)
{
  return text_len / 4 * 3;
}

// Writes the encoding of `len` bytes of `data` and a NUL into `out` of `cap` bytes. False, with `out` empty when
// `cap` > 0, when `cap` is below base64_encoded_len(len) + 1 or `data` is nullptr with `len` > 0.
bool base64_encode(const std::uint8_t *data, std::size_t len, char *out, std::size_t cap);

// Decodes `text` into `out` of `cap` bytes and sets `out_len`. False, with `out_len` 0, when the length is not a
// multiple of 4, a character is outside the alphabet, '=' stands anywhere but in the last one or two places, the
// bits a padding leaves unused are not zero (only the canonical encoding is accepted, RFC 4648 section 3.5), or the
// result does not fit `cap`. An empty text decodes to 0 bytes.
bool base64_decode(std::string_view text, std::uint8_t *out, std::size_t cap, std::size_t &out_len);

} // namespace core_text
