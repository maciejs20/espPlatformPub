#pragma once

// Strict JSON reader of the HTTPS SMS channels: the same documents as JavaScript's JSON.parse accepts (RFC 8259, no
// comments, no single quotes, no trailing text, no leading zeros), with a number kept as its literal so the channel
// library renders `credit` exactly as Node's String(number) does. ArduinoJson is not used here because it stores a
// short decimal as a 32-bit float (0.01 reads back as 0.0099999997764825821) and parses longer ones inexactly
// (1234567.89 is one unit in the last place off), which would change the credit shown by the connection check. A lone
// surrogate escape reads as U+FFFD (JavaScript keeps the lone surrogate); an invalid UTF-8 byte of a string is kept.
// Nesting deeper than kMaxDepth and more than kMaxValues values are refused (the device stack and heap are small; no
// gateway answer is that large). Pure: any task, the caller bounds the size of the text.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace notify::https::json
{

// Deepest nesting of arrays and objects accepted.
inline constexpr int kMaxDepth = 32;
// Most values (every scalar, array and object counts one) a text may hold. Real gateway replies hold fewer than 20;
// each value costs about 100 bytes of heap plus its text, measured about 40 times the body, so a hostile body must
// not allocate without bound (a failed allocation aborts the device).
inline constexpr std::size_t kMaxValues = 256;

// Kind of a value.
enum class Kind : uint8_t
{
  Null,
  Bool,
  Number,
  String,
  Array,
  Object,
};

// A parsed JSON value. The members of an object keep their order; for a repeated key the last one wins, as in
// JavaScript.
struct Value
{
  Kind kind = Kind::Null;
  bool boolean = false;
  std::string text; // String: the characters; Number: the literal as written
  std::vector<Value> items;       // Array: the elements; Object: the member values
  std::vector<std::string> keys;  // Object: the member names, parallel to items

  // The member `key` of an object, a null value for a missing key or a value that is not an object.
  const Value &member(std::string_view name) const;
  // Element `index` of an array, a null value out of range or for a value that is not an array.
  const Value &item(std::size_t index) const;
  // Whether this is an object or an array (`typeof value === 'object'` and not null).
  bool is_container() const;
};

// Parses a complete JSON text; nothing when it is not one (what makes JSON.parse throw, or nests too deep).
std::optional<Value> parse(std::string_view text);

} // namespace notify::https::json
