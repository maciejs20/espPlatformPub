// Browser cache decision of the embedded page files (asset_cache.h).

#include "asset_cache.h"

#include <cstdio>

namespace asset_cache
{

// Walks the '&' separated parameters; a parameter matches only with its whole name followed by '='.
std::string_view query_value(std::string_view query, std::string_view key)
{
  while (!query.empty())
  {
    const std::size_t amp = query.find('&');
    const std::string_view param = query.substr(0, amp);
    if (param.size() > key.size() && param.starts_with(key) && param[key.size()] == '=')
    {
      return param.substr(key.size() + 1);
    }
    if (amp == std::string_view::npos)
    {
      break;
    }
    query.remove_prefix(amp + 1);
  }
  return {};
}

// Content types come from the generator's table, "text/html; charset=utf-8" for a page.
bool is_html_type(std::string_view content_type)
{
  return content_type.starts_with("text/html");
}

// An empty version never matches, also against an empty hash.
void cache_control(bool is_html, std::string_view version, std::string_view current_hash, std::uint32_t max_age_s,
                   char (&out)[kCacheControlBytes])
{
  if (max_age_s > 0 && !is_html && !version.empty() && version == current_hash)
  {
    std::snprintf(out, sizeof(out), "max-age=%lu, immutable", static_cast<unsigned long>(max_age_s));
    return;
  }
  std::snprintf(out, sizeof(out), "no-cache");
}

} // namespace asset_cache
