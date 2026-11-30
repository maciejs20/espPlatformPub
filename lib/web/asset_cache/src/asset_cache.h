#pragma once

// Browser cache decision of the embedded page files.  The generator (scripts/build/embed_web.py) writes ?v=<page set
// hash> into the references of the HTML pages, so only a reference from the current page set can name the current hash.
// Such a file may be kept without asking, because any change of the page set changes the reference; everything else is
// revalidated by its ETag.
//
// Pure logic, no threads or state - tested natively (test/native/web/test_asset_cache).

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace asset_cache
{

// Room for the longest value with its terminator: "max-age=4294967295, immutable".
constexpr std::size_t kCacheControlBytes = 30;

// Value of the first `key` parameter of `query` (the URI text after '?', '&' separated, not decoded); empty when it is
// absent or has no '='.  The result points into `query`, so a query of any length needs no buffer.
std::string_view query_value(std::string_view query, std::string_view key);

// true = `content_type` is an HTML page.
bool is_html_type(std::string_view content_type);

// Writes the Cache-Control value into `out`: "max-age=<max_age_s>, immutable" only when `max_age_s` > 0, the file is
// not an HTML page and `version` (never empty) equals `current_hash` exactly; otherwise "no-cache".
void cache_control(bool is_html, std::string_view version, std::string_view current_hash, std::uint32_t max_age_s,
                   char (&out)[kCacheControlBytes]);

} // namespace asset_cache
