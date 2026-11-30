// If-None-Match decision of a revalidated JSON reply (etag_match.h).

#include "etag_match.h"

namespace etag_match
{

namespace
{

// true = `c` may stand inside the quotes of an entity tag (RFC 9110 etagc).
bool is_etagc(char c)
{
  const auto u = static_cast<unsigned char>(c);
  return u == 0x21 || (u >= 0x23 && u != 0x7F);
}

// true = `c` is optional white space of a list (RFC 9110 OWS).
bool is_ows(char c)
{
  return c == ' ' || c == '\t';
}

// The opaque tag of `etag` (quotes included, "W/" dropped); empty when `etag` is not one entity tag.
std::string_view opaque(std::string_view etag)
{
  if (etag.starts_with("W/"))
  {
    etag.remove_prefix(2);
  }
  if (etag.size() < 2 || etag.front() != '"' || etag.back() != '"')
  {
    return {};
  }
  for (const char c : etag.substr(1, etag.size() - 2))
  {
    if (!is_etagc(c))
    {
      return {};
    }
  }
  return etag;
}

// `text` without the optional white space at both ends.
std::string_view trim(std::string_view text)
{
  while (!text.empty() && is_ows(text.front()))
  {
    text.remove_prefix(1);
  }
  while (!text.empty() && is_ows(text.back()))
  {
    text.remove_suffix(1);
  }
  return text;
}

// Takes the entity tag at the front of `rest` with the white space after it and the comma that ends it; returns the tag
// (empty when the front is not a whole entity tag followed by a comma or the end of the list).
std::string_view next_tag(std::string_view &rest)
{
  const std::size_t start = rest.starts_with("W/") ? 2 : 0;
  if (rest.size() <= start || rest[start] != '"')
  {
    return {};
  }
  const std::size_t close = rest.find('"', start + 1);
  if (close == std::string_view::npos)
  {
    return {};
  }
  const std::string_view tag = rest.substr(0, close + 1);
  if (opaque(tag).empty())
  {
    return {};
  }
  rest.remove_prefix(close + 1);
  rest = trim(rest);
  if (!rest.empty() && rest.front() != ',')
  {
    return {};
  }
  return tag;
}

} // namespace

// See etag_match.h.
bool valid(std::string_view etag)
{
  return !opaque(etag).empty();
}

// Reads the list element by element so a quoted tag may hold a comma; a malformed element anywhere rejects the whole
// list (a match before it does not count).
bool if_none_match(std::string_view header, std::string_view etag)
{
  const std::string_view want = opaque(etag);
  if (want.empty() || header.size() >= kHeaderBytes)
  {
    return false;
  }
  std::string_view rest = trim(header);
  if (rest == "*")
  {
    return true;
  }
  bool matched = false;
  while (!rest.empty())
  {
    if (rest.front() == ',' || is_ows(rest.front()))
    {
      rest.remove_prefix(1);
      continue;
    }
    const std::string_view tag = next_tag(rest);
    if (tag.empty())
    {
      return false;
    }
    matched = matched || opaque(tag) == want;
  }
  return matched;
}

} // namespace etag_match
