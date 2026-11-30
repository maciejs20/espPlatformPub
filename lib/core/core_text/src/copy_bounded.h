#pragma once

// Bounded text copy into fixed char fields. Header only, no state; any thread, as long as the buffers are not shared.
//
// Same result as strncpy: at most `n` bytes of `src`, the rest of the `n` bytes zero-filled, no terminator when `src`
// has `n` or more characters. Since ESP-IDF 5.5 the SDK flags no longer hold -fno-builtin-strncpy, so GCC judges every
// strncpy that may cut its source (-Wstringop-truncation), also when the caller terminates the field itself (Z-921).
// Cutting is the purpose here: the length is taken first, which states it to the compiler.

#include <cstddef>
#include <cstring>

namespace core_text
{

// Copies at most `n` bytes of the text `src` to `dst` and zero-fills the rest of the `n` bytes. `src` must be a valid
// pointer, `dst` must hold `n` bytes and must not overlap `src`. The caller terminates the field when `src` may fill
// it.
inline void copy_bounded(char *dst, const char *src, std::size_t n)
{
  const std::size_t len = strnlen(src, n);
  std::memcpy(dst, src, len);
  std::memset(dst + len, 0, n - len);
}

} // namespace core_text
