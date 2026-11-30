#pragma once

// Blank sets, trimming and small character tests of text fields. Part of lib/core/core_text. Pure functions, no state:
// any thread.
//
// Two blank sets, chosen by name:
// - ASCII blanks: space, \t, \n, \v, \f, \r (U+0020, U+0009-U+000D), the C isspace() set of the "C" locale.
// - JS blanks: what JavaScript String.prototype.trim() removes (ECMAScript WhiteSpace + LineTerminator), as code points
//   of UTF-8 text: U+0009-U+000D, U+0020, U+00A0, U+1680, U+2000-U+200A, U+2028, U+2029, U+202F, U+205F, U+3000,
//   U+FEFF. That is the whole set: none of it is a surrogate, so each can appear in valid UTF-8. An invalid UTF-8
//   byte is never blank, so a trim stops at it.

#include <cstdint>
#include <string_view>

namespace core_text
{

// True for an ASCII blank byte.
bool is_ascii_blank(char c);

// True for a code point of the JS blank set.
bool is_js_blank(std::uint32_t cp);

// `text` without its leading and trailing ASCII blanks (a view into `text`).
std::string_view trim_ascii_view(std::string_view text);

// `text` without its leading and trailing JS blanks (a view into `text`, cut at code point boundaries); the same as
// String.prototype.trim() on the decoded text when `text` is valid UTF-8.
std::string_view trim_js_view(std::string_view text);

// True when `text` is not empty and holds only '0'-'9'.
bool all_digits(std::string_view text);

// Value of a hex digit ('0'-'9', 'a'-'f', 'A'-'F'): 0-15; -1 for any other byte.
int hex_value(char c);

} // namespace core_text
