#pragma once

// If-None-Match decision of a JSON reply that the browser may revalidate (web::send_json() with an ETag, contract
// section 15): true sends 304 Not Modified, false the full reply.  Every doubt answers false, so a header that cannot
// be read only costs the full reply, never a wrong 304.
//
// Pure logic, no threads or state - tested natively (test/native/web/test_etag_match).

#include <cstddef>
#include <string_view>

namespace etag_match
{

// Room for the If-None-Match value with its terminator: a few entity tags of a browser cache entry.  A longer value
// cannot be read whole into a buffer of this size and never matches (the full reply goes out).
constexpr std::size_t kHeaderBytes = 128;

// true = `etag` is one entity tag: optional "W/", then a quoted opaque tag of RFC 9110 etagc characters (0x21,
// 0x23-0x7E, 0x80-0xFF).
bool valid(std::string_view etag);

// true = the If-None-Match value `header` matches the current `etag` of the reply (RFC 9110 13.1.2): "*", or one
// element of the comma separated list (optional spaces and tabs around elements, empty elements allowed, a comma inside
// the quotes belongs to the tag) equal to `etag` by the weak comparison (the opaque tags equal, "W/" on either side
// ignored).  false for an invalid `etag`, an empty, blank or malformed `header` (the whole list is then ignored) and a
// `header` of kHeaderBytes or more.
bool if_none_match(std::string_view header, std::string_view etag);

} // namespace etag_match
