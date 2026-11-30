// Text helpers of the HTTPS channel replies (https_reply_text.h): the redaction of phone numbers and keys in a
// detail, JavaScript's String() and truthiness of a parsed value and the reading of a reply body as Node reads it.

#include "https_reply_text.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "https_channels.h"
#include "notify_settings.h"
#include "text_blank.h"
#include "utf8.h"

namespace notify::https::detail
{

namespace
{

// What a gateway may echo back and a detail must not carry (PHONE_IN_TEXT and KEY_IN_TEXT of channels.js): a phone
// number (a digit, 7 or more digits, spaces or dashes, a digit; an optional `+` before it) and a 30 character token
// or key (Pushover format).
constexpr std::size_t kPhoneMiddleMin = 7;
constexpr std::size_t kKeyLength = 30;
// The most digits of a JavaScript number text before it turns to exponent form (Number::toString, ECMA-262).
constexpr int kNumberDigitsMax = 21;
// Shortest round trip of a double needs at most 17 significant digits.
constexpr int kDoubleDigitsMax = 17;
// Exponent below which Number::toString writes `0.000001`-style, above it the exponent form (1e-7).
constexpr int kNumberSmallExponent = -6;

// One decoded character of a text: where its bytes are and its code point (-1 for an invalid byte).
struct Glyph
{
  std::size_t pos = 0;
  std::size_t length = 0;
  int32_t code = 0;
};

// The characters of UTF-8 text.
std::vector<Glyph> glyphs_of(std::string_view text)
{
  std::vector<Glyph> out;
  for (std::size_t pos = 0; pos < text.size();)
  {
    const std::size_t start = pos;
    const int32_t code = next_code_point(text, pos);
    out.push_back({ start, pos - start, code });
  }
  return out;
}

// Whether a code point is an ASCII digit (`\d` of JavaScript without the u flag).
bool is_digit(int32_t code)
{
  return code >= '0' && code <= '9';
}

// Whether a byte is a word character (`\w` of JavaScript: A-Z a-z 0-9 _).
bool is_word(char c)
{
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

// The index after the phone number that starts at glyph `from` (`\+?\d(?:[\d\s-]{7,})\d`, the longest match as the
// greedy expression finds it), or 0 when none starts there.
std::size_t phone_end(const std::vector<Glyph> &glyphs, std::size_t from)
{
  std::size_t first = from;
  if (first < glyphs.size() && glyphs[first].code == '+')
  {
    ++first;
  }
  if (first >= glyphs.size() || !is_digit(glyphs[first].code))
  {
    return 0;
  }
  const std::size_t run_start = first + 1;
  std::size_t run = 0; // the maximal run of digits, white space and dashes after the first digit
  while (run_start + run < glyphs.size())
  {
    const int32_t code = glyphs[run_start + run].code;
    if (!is_digit(code) && code != '-' && !core_text::is_js_blank(static_cast<uint32_t>(code)))
    {
      break;
    }
    ++run;
  }
  for (std::size_t last = run; last-- > kPhoneMiddleMin;)
  {
    if (is_digit(glyphs[run_start + last].code))
    {
      return run_start + last + 1;
    }
  }
  return 0;
}

// The text with every phone number replaced by `***`.
std::string redact_phones(std::string_view text)
{
  const std::vector<Glyph> glyphs = glyphs_of(text);
  std::string out;
  for (std::size_t i = 0; i < glyphs.size();)
  {
    const std::size_t end = phone_end(glyphs, i);
    if (end != 0)
    {
      out.append(kRedacted);
      i = end;
    }
    else
    {
      out.append(text.substr(glyphs[i].pos, glyphs[i].length));
      ++i;
    }
  }
  return out;
}

// The text with every 30 character key replaced by `***`: `\b[A-Za-z0-9]{30}\b` is a whole run of word characters
// that is 30 long and holds no underscore.
std::string redact_keys(std::string_view text)
{
  std::string out;
  for (std::size_t pos = 0; pos < text.size();)
  {
    if (!is_word(text[pos]))
    {
      out.push_back(text[pos++]);
      continue;
    }
    std::size_t end = pos;
    bool underscore = false;
    while (end < text.size() && is_word(text[end]))
    {
      underscore = underscore || text[end] == '_';
      ++end;
    }
    if (end - pos == kKeyLength && !underscore)
    {
      out.append(kRedacted);
    }
    else
    {
      out.append(text.substr(pos, end - pos));
    }
    pos = end;
  }
  return out;
}

} // namespace

// Every run of white space as one space, the ends trimmed (`replace(/\s+/g, ' ').trim()`).
std::string fold_spaces(std::string_view text)
{
  std::string out;
  bool pending = false;
  for (const Glyph &glyph : glyphs_of(text))
  {
    if (core_text::is_js_blank(static_cast<uint32_t>(glyph.code)))
    {
      pending = !out.empty();
      continue;
    }
    if (pending)
    {
      out.push_back(' ');
      pending = false;
    }
    out.append(text.substr(glyph.pos, glyph.length));
  }
  return out;
}

// The decimal text of the shortest `digits` of a number whose decimal point sits after `point` digits, in the form of
// Number::toString: plain from 1e-6 up to 1e21, exponent form outside.
std::string place_point(const std::string &digits, int point)
{
  std::string out;
  const int count = static_cast<int>(digits.size());
  if (count <= point && point <= kNumberDigitsMax)
  {
    out += digits + std::string(static_cast<std::size_t>(point - count), '0');
  }
  else if (0 < point && point <= kNumberDigitsMax)
  {
    out += digits.substr(0, static_cast<std::size_t>(point)) + "." + digits.substr(static_cast<std::size_t>(point));
  }
  else if (kNumberSmallExponent < point && point <= 0)
  {
    out += "0." + std::string(static_cast<std::size_t>(-point), '0') + digits;
  }
  else
  {
    const int exponent = point - 1;
    out += digits.substr(0, 1);
    if (count > 1)
    {
      out += "." + digits.substr(1);
    }
    out += (exponent < 0 ? "e-" : "e+") + std::to_string(std::abs(exponent));
  }
  return out;
}

// JavaScript's Number::toString of a finite double: the shortest digits that read back as the same double, in decimal
// form from 1e-6 up to 1e21 and in exponent form (`1e+21`, `1.5e-7`) outside. The digits come from the shortest
// `%.*e` that reads back equal, which is the closest of that length; for a few powers of two at binade edges outside
// 1e-7..1e22 the last digit may differ from V8's (not reachable by a credit).
std::string number_text(double value)
{
  if (std::isnan(value))
  {
    return "NaN";
  }
  if (value == 0)
  {
    return "0";
  }
  std::string out = value < 0 ? "-" : "";
  value = std::fabs(value);
  if (std::isinf(value))
  {
    return out + "Infinity";
  }
  char buffer[40];
  for (int precision = 0; precision < kDoubleDigitsMax; ++precision)
  {
    std::snprintf(buffer, sizeof buffer, "%.*e", precision, value);
    if (std::strtod(buffer, nullptr) == value)
    {
      break;
    }
  }
  const std::string scientific = buffer; // d[.ddd]e[+-]XX
  const std::size_t mark = scientific.find('e');
  std::string digits = scientific.substr(0, 1);
  if (mark > 2)
  {
    digits += scientific.substr(2, mark - 2);
  }
  const int point = std::atoi(scientific.c_str() + mark + 1) + 1; // the decimal point sits after `point` digits
  return out + place_point(digits, point);
}

// Allowed continuation bytes of the sequence a lead byte starts (WHATWG UTF-8 decoder): how many follow and the range
// of the first of them (the others are 80..BF); `follow` 0 for a byte that starts no sequence.
struct Utf8Lead
{
  unsigned follow = 0;
  unsigned char low = 0x80;
  unsigned char high = 0xBF;
};

// The shape of the sequence led by `lead` (above 0x7F).
Utf8Lead utf8_lead(unsigned char lead)
{
  Utf8Lead shape;
  if (lead >= 0xC2 && lead <= 0xDF)
  {
    shape.follow = 1;
  }
  else if (lead >= 0xE0 && lead <= 0xEF)
  {
    shape.follow = 2;
    shape.low = lead == 0xE0 ? 0xA0 : shape.low;
    shape.high = lead == 0xED ? 0x9F : shape.high;
  }
  else if (lead >= 0xF0 && lead <= 0xF4)
  {
    shape.follow = 3;
    shape.low = lead == 0xF0 ? 0x90 : shape.low;
    shape.high = lead == 0xF4 ? 0x8F : shape.high;
  }
  return shape;
}

// The end of the longest valid prefix of the sequence at `start` (its lead byte included); the whole sequence when
// `valid` stays true, else the offending byte, which the decoder reads again.
std::size_t utf8_sequence_end(std::string_view text, std::size_t start, Utf8Lead shape, bool &valid)
{
  std::size_t next = start + 1;
  valid = true;
  for (unsigned k = 0; k < shape.follow && valid; ++k)
  {
    const unsigned char byte = next < text.size() ? static_cast<unsigned char>(text[next]) : 0;
    valid = next < text.size() && byte >= shape.low && byte <= shape.high;
    next += valid ? 1 : 0;
    shape.low = 0x80;
    shape.high = 0xBF;
  }
  return next;
}

// The text with every invalid UTF-8 sequence replaced by U+FFFD as the WHATWG decoder of Node's fetch `.text()` does
// (one replacement per maximal invalid subpart; overlong forms, surrogates and code points above U+10FFFF invalid).
std::string decode_utf8(std::string_view text)
{
  std::string out;
  for (std::size_t i = 0; i < text.size();)
  {
    const Utf8Lead shape = utf8_lead(static_cast<unsigned char>(text[i]));
    if (static_cast<unsigned char>(text[i]) < 0x80)
    {
      out.push_back(text[i++]);
      continue;
    }
    bool valid = false;
    const std::size_t next = shape.follow == 0 ? i + 1 : utf8_sequence_end(text, i, shape, valid);
    if (valid)
    {
      out.append(text.substr(i, next - i));
    }
    else
    {
      out.append(kReplacementUtf8);
    }
    i = next;
  }
  return out;
}

// Makes a text safe for a detail (clean of channels.js): no phone number, no 30 character key, one line, at most
// kDetailMax UTF-16 units.
std::string clean(std::string_view text)
{
  const std::string folded = fold_spaces(redact_keys(redact_phones(text)));
  std::string cut(folded, 0, core_text::utf16_cut(folded, kDetailMax));
  if (cut.size() < folded.size() && core_text::utf16_length(cut) < kDetailMax)
  {
    cut += kReplacementUtf8; // the cut splits a surrogate pair: Node's slice leaves a lone surrogate, shown as U+FFFD
  }
  return cut;
}

// Parses a reply body as Node reads it: decoded with U+FFFD for invalid UTF-8, then JSON.parse. Nothing when it is not
// JSON or longer than kReplyMax bytes (a hostile body must not exhaust the heap). A leading byte order mark is part of
// the text here, as in channels.js; the HTTPS transport drops it first, as fetch `.text()` does.
std::optional<json::Value> parse_reply(std::string_view body)
{
  if (body.size() > kReplyMax)
  {
    return std::nullopt;
  }
  return json::parse(decode_utf8(body));
}

// The number of a literal as JavaScript reads it (the nearest double).
double number_of(const json::Value &value)
{
  return std::strtod(value.text.c_str(), nullptr);
}

// JavaScript's String(value) of a parsed JSON value: text as is, numbers as Number::toString, `true`/`false`, `null`
// as "null", an array as its items joined by "," (null items empty), an object as "[object Object]".
std::string js_string(const json::Value &value)
{
  switch (value.kind)
  {
  case json::Kind::String:
    return value.text;
  case json::Kind::Bool:
    return value.boolean ? "true" : "false";
  case json::Kind::Number:
    return number_text(number_of(value));
  case json::Kind::Array:
  {
    std::string out;
    for (std::size_t i = 0; i < value.items.size(); ++i)
    {
      out += i == 0 ? "" : ",";
      out += value.items[i].kind == json::Kind::Null ? "" : js_string(value.items[i]);
    }
    return out;
  }
  case json::Kind::Object:
    return "[object Object]";
  case json::Kind::Null:
    break;
  }
  return "null";
}

// JavaScript truthiness of a parsed JSON value: false for null, false, 0 and the empty text, true for the rest
// (objects and arrays included).
bool truthy(const json::Value &value)
{
  switch (value.kind)
  {
  case json::Kind::Null:
    return false;
  case json::Kind::Bool:
    return value.boolean;
  case json::Kind::Number:
    return number_of(value) != 0;
  case json::Kind::String:
    return !value.text.empty();
  case json::Kind::Array:
  case json::Kind::Object:
    break;
  }
  return true;
}

// `value === 1` of JavaScript: a number equal to one, not the text "1" and not `true`.
bool is_one(const json::Value &value)
{
  return value.kind == json::Kind::Number && number_of(value) == 1.0;
}

// `value.errors.join('; ')` cleaned, '' unless `errors` is an array (Pushover's reasons).
std::string reasons_of(const json::Value &value)
{
  const json::Value &errors = value.member("errors");
  if (errors.kind != json::Kind::Array)
  {
    return "";
  }
  std::string joined;
  for (std::size_t i = 0; i < errors.items.size(); ++i)
  {
    joined += i == 0 ? "" : "; ";
    joined += errors.items[i].kind == json::Kind::Null ? "" : js_string(errors.items[i]);
  }
  return clean(joined);
}

} // namespace notify::https::detail
