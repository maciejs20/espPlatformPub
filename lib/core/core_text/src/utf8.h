#pragma once

// UTF-8 text in byte strings (RFC 3629): validation, code point decoding, cuts at a code point boundary and the
// length and cut in UTF-16 code units (what a browser's String.length counts). Part of lib/core/core_text.
// Pure functions, no state: any thread.
//
// Valid means RFC 3629: no overlong form, no surrogate (U+D800-U+DFFF), nothing above U+10FFFF, no stray
// continuation byte, no cut sequence. Where a function walks text that may be invalid, each byte that does not start
// a valid sequence counts as one character of one byte (one UTF-16 unit). This is not the WHATWG decoder count: a
// browser replaces one maximal subpart of a cut sequence with one U+FFFD (E2 82 'a' gives 2 units, here 3).

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core_text
{

// Length in bytes (1-4) of the valid UTF-8 sequence that starts at `pos` of `text`; 0 when `pos` is at or past the
// end or the bytes there are no valid sequence.
std::size_t utf8_char_len(std::string_view text, std::size_t pos);

// True when the whole `text` is valid UTF-8 (an empty text is valid).
bool utf8_valid(std::string_view text);

// Decodes the code point at `pos` into `cp` and advances `pos` past it. False, with `pos` and `cp` unchanged, at the
// end of the text or at an invalid sequence.
bool utf8_next(std::string_view text, std::size_t &pos, std::uint32_t &cp);

// Length of the longest prefix of `text` with at most `max_bytes` bytes that ends at a character boundary (an invalid
// byte is a character of its own), so a cut never splits a valid sequence.
std::size_t utf8_cut(std::string_view text, std::size_t max_bytes);

// Number of UTF-16 code units of `text`, as JavaScript String.length counts it: 2 for a code point above U+FFFF, 1
// for any other code point and 1 for each invalid byte.
std::size_t utf16_length(std::string_view text);

// Length in bytes of the longest prefix of `text` with at most `max_units` UTF-16 code units (counted as
// utf16_length), never splitting a surrogate pair or a UTF-8 sequence.
std::size_t utf16_cut(std::string_view text, std::size_t max_units);

} // namespace core_text
