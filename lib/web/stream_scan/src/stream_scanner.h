#pragma once

// Pattern search in a stream fed in chunks of any length (also when the pattern is cut at a chunk boundary).
//
// Pure logic, tested natively (test/native/web/test_stream_scanner).  A scanner belongs to one task; it keeps only
// the last pattern length - 1 bytes of the stream (on its owner's stack or object).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace streamscan
{

// Position of the first occurrence of `needle` in `hay`, or -1 (also for an empty needle or a shorter haystack).
inline long find(const uint8_t *hay, size_t hay_len, const uint8_t *needle, size_t needle_len)
{
  if (needle_len == 0 || hay_len < needle_len)
  {
    return -1;
  }
  const size_t last = hay_len - needle_len;
  for (size_t i = 0; i <= last; ++i)
  {
    if (hay[i] == needle[0] && std::memcmp(hay + i, needle, needle_len) == 0)
    {
      return static_cast<long>(i);
    }
  }
  return -1;
}

// Finds one pattern in a chunked stream.  `MaxPattern` is the longest pattern it accepts (size of the boundary buffer).
template <size_t MaxPattern>
class StreamScanner
{
public:
  // The pattern must outlive the scanner.  An empty pattern or one longer than MaxPattern is never found.
  StreamScanner(const void *pattern, size_t len)
      : pattern_(static_cast<const uint8_t *>(pattern)), len_(len), valid_(len != 0 && len <= MaxPattern)
  {
  }

  // Feeds the next `n` bytes of the stream; does nothing once the pattern was found, for an invalid pattern or for
  // an empty chunk.
  void feed(const void *chunk, size_t n)
  {
    if (found_ || !valid_ || n == 0)
    {
      return;
    }
    const uint8_t *data = static_cast<const uint8_t *>(chunk);
    const size_t keep = len_ - 1;
    // 1) The boundary: the tail of the earlier data + the start of this chunk.
    const size_t head = n < keep ? n : keep;
    uint8_t joint[2 * MaxPattern];
    std::memcpy(joint, tail_, tail_len_);
    std::memcpy(joint + tail_len_, data, head);
    if (find(joint, tail_len_ + head, pattern_, len_) >= 0 || find(data, n, pattern_, len_) >= 0)
    {
      found_ = true;
      return;
    }
    // 2) The new tail = the last `keep` bytes of the stream.
    if (n >= keep)
    {
      std::memcpy(tail_, data + n - keep, keep);
      tail_len_ = keep;
    }
    else
    {
      // head == n: `joint` holds the whole earlier tail and the whole chunk.
      const size_t total = tail_len_ + n;
      const size_t k = total < keep ? total : keep;
      std::memcpy(tail_, joint + total - k, k);
      tail_len_ = k;
    }
  }

  // True once the pattern was found.
  bool found() const { return found_; }

private:
  const uint8_t *pattern_;
  size_t len_;
  bool valid_;
  uint8_t tail_[MaxPattern] = {};
  size_t tail_len_ = 0;
  bool found_ = false;
};

} // namespace streamscan
