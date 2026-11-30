// Strict JSON reader of the HTTPS SMS channels (https_json.h).

#include "https_json.h"

namespace notify::https::json
{

namespace
{

// The null value returned for a missing member or element.
const Value kNull;

// Replacement character for a lone surrogate escape.
constexpr uint32_t kReplacement = 0xFFFD;

// Recursive descent over a text; `depth` counts the open arrays and objects.
class Reader
{
public:
  explicit Reader(std::string_view text) : text_(text)
  {
  }

  // Reads the whole text as one value.
  bool read_document(Value &out)
  {
    skip_space();
    if (!read_value(out, 0))
    {
      return false;
    }
    skip_space();
    return pos_ == text_.size();
  }

private:
  // Skips JSON white space (space, tab, line feed, carriage return).
  void skip_space()
  {
    while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' ||
                                   text_[pos_] == '\r'))
    {
      ++pos_;
    }
  }

  // Consumes `c` when it is next.
  bool take(char c)
  {
    if (pos_ < text_.size() && text_[pos_] == c)
    {
      ++pos_;
      return true;
    }
    return false;
  }

  // Consumes the literal `word` when it is next.
  bool take_word(std::string_view word)
  {
    if (text_.substr(pos_, word.size()) == word)
    {
      pos_ += word.size();
      return true;
    }
    return false;
  }

  // Reads one value at the current position.
  bool read_value(Value &out, int depth)
  {
    if (pos_ >= text_.size() || ++values_ > kMaxValues)
    {
      return false;
    }
    const char c = text_[pos_];
    if (c == '{')
    {
      return read_object(out, depth);
    }
    if (c == '[')
    {
      return read_array(out, depth);
    }
    if (c == '"')
    {
      out.kind = Kind::String;
      return read_string(out.text);
    }
    if (c == '-' || (c >= '0' && c <= '9'))
    {
      out.kind = Kind::Number;
      return read_number(out.text);
    }
    return read_literal(out);
  }

  // Reads `true`, `false` or `null`.
  bool read_literal(Value &out)
  {
    if (take_word("true"))
    {
      out.kind = Kind::Bool;
      out.boolean = true;
      return true;
    }
    if (take_word("false"))
    {
      out.kind = Kind::Bool;
      return true;
    }
    out.kind = Kind::Null;
    return take_word("null");
  }

  // Counts the digits at the current position and moves past them.
  std::size_t skip_digits()
  {
    const std::size_t start = pos_;
    while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
    {
      ++pos_;
    }
    return pos_ - start;
  }

  // Reads a number literal: `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?`.
  bool read_number(std::string &literal)
  {
    const std::size_t start = pos_;
    take('-');
    if (pos_ < text_.size() && text_[pos_] == '0')
    {
      ++pos_;
    }
    else if (skip_digits() == 0)
    {
      return false;
    }
    if (take('.') && skip_digits() == 0)
    {
      return false;
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E'))
    {
      ++pos_;
      if (!take('+'))
      {
        take('-');
      }
      if (skip_digits() == 0)
      {
        return false;
      }
    }
    literal.assign(text_.substr(start, pos_ - start));
    return true;
  }

  // Reads four hex digits.
  bool read_hex4(uint32_t &out)
  {
    if (pos_ + 4 > text_.size())
    {
      return false;
    }
    out = 0;
    for (int i = 0; i < 4; ++i)
    {
      const char c = text_[pos_++];
      uint32_t digit = 0;
      if (c >= '0' && c <= '9')
      {
        digit = static_cast<uint32_t>(c - '0');
      }
      else if (c >= 'a' && c <= 'f')
      {
        digit = static_cast<uint32_t>(c - 'a' + 10);
      }
      else if (c >= 'A' && c <= 'F')
      {
        digit = static_cast<uint32_t>(c - 'A' + 10);
      }
      else
      {
        return false;
      }
      out = out * 16 + digit;
    }
    return true;
  }

  // Appends a code point as UTF-8.
  static void append_utf8(std::string &out, uint32_t code)
  {
    if (code < 0x80)
    {
      out.push_back(static_cast<char>(code));
    }
    else if (code < 0x800)
    {
      out.push_back(static_cast<char>(0xC0 | (code >> 6)));
      out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
    else if (code < 0x10000)
    {
      out.push_back(static_cast<char>(0xE0 | (code >> 12)));
      out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
    else
    {
      out.push_back(static_cast<char>(0xF0 | (code >> 18)));
      out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
  }

  // Reads the code point of a `\u` escape (the `\u` already consumed), joining a surrogate pair.
  bool read_unicode_escape(std::string &out)
  {
    uint32_t code = 0;
    if (!read_hex4(code))
    {
      return false;
    }
    if (code >= 0xD800 && code <= 0xDBFF && text_.substr(pos_, 2) == "\\u")
    {
      const std::size_t saved = pos_;
      uint32_t low = 0;
      pos_ += 2;
      if (read_hex4(low) && low >= 0xDC00 && low <= 0xDFFF)
      {
        append_utf8(out, 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00));
        return true;
      }
      pos_ = saved;
    }
    append_utf8(out, code >= 0xD800 && code <= 0xDFFF ? kReplacement : code);
    return true;
  }

  // Reads the character after a backslash.
  bool read_escape(std::string &out)
  {
    if (pos_ >= text_.size())
    {
      return false;
    }
    const char c = text_[pos_++];
    switch (c)
    {
    case '"':
    case '\\':
    case '/':
      out.push_back(c);
      return true;
    case 'b':
      out.push_back('\b');
      return true;
    case 'f':
      out.push_back('\f');
      return true;
    case 'n':
      out.push_back('\n');
      return true;
    case 'r':
      out.push_back('\r');
      return true;
    case 't':
      out.push_back('\t');
      return true;
    case 'u':
      return read_unicode_escape(out);
    default:
      return false;
    }
  }

  // Reads a string literal at the opening quote; a control character inside is refused.
  bool read_string(std::string &out)
  {
    take('"');
    out.clear();
    while (pos_ < text_.size())
    {
      const char c = text_[pos_++];
      if (c == '"')
      {
        return true;
      }
      if (static_cast<unsigned char>(c) < 0x20)
      {
        return false;
      }
      if (c != '\\')
      {
        out.push_back(c);
      }
      else if (!read_escape(out))
      {
        return false;
      }
    }
    return false;
  }

  // Reads an array at its `[`.
  bool read_array(Value &out, int depth)
  {
    if (depth >= kMaxDepth)
    {
      return false;
    }
    take('[');
    out.kind = Kind::Array;
    skip_space();
    if (take(']'))
    {
      return true;
    }
    for (;;)
    {
      out.items.emplace_back();
      skip_space();
      if (!read_value(out.items.back(), depth + 1))
      {
        return false;
      }
      skip_space();
      if (take(']'))
      {
        return true;
      }
      if (!take(','))
      {
        return false;
      }
    }
  }

  // Reads an object at its `{`.
  bool read_object(Value &out, int depth)
  {
    if (depth >= kMaxDepth)
    {
      return false;
    }
    take('{');
    out.kind = Kind::Object;
    skip_space();
    if (take('}'))
    {
      return true;
    }
    for (;;)
    {
      skip_space();
      if (pos_ >= text_.size() || text_[pos_] != '"')
      {
        return false;
      }
      out.keys.emplace_back();
      if (!read_string(out.keys.back()))
      {
        return false;
      }
      skip_space();
      if (!take(':'))
      {
        return false;
      }
      skip_space();
      out.items.emplace_back();
      if (!read_value(out.items.back(), depth + 1))
      {
        return false;
      }
      skip_space();
      if (take('}'))
      {
        return true;
      }
      if (!take(','))
      {
        return false;
      }
    }
  }

  std::string_view text_;
  std::size_t pos_ = 0;
  std::size_t values_ = 0; // values read so far, bounded by kMaxValues
};

} // namespace

// See https_json.h.
const Value &Value::member(std::string_view name) const
{
  if (kind == Kind::Object)
  {
    for (std::size_t i = keys.size(); i-- > 0;)
    {
      if (keys[i] == name)
      {
        return items[i];
      }
    }
  }
  return kNull;
}

// See https_json.h.
const Value &Value::item(std::size_t index) const
{
  return kind == Kind::Array && index < items.size() ? items[index] : kNull;
}

// See https_json.h.
bool Value::is_container() const
{
  return kind == Kind::Array || kind == Kind::Object;
}

// See https_json.h.
std::optional<Value> parse(std::string_view text)
{
  Value value;
  if (!Reader(text).read_document(value))
  {
    return std::nullopt;
  }
  return value;
}

} // namespace notify::https::json
