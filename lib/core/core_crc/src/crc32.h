#pragma once

// CRC-32 of IEEE 802.3 (zlib, PNG, Ethernet): polynomial 0x04C11DB7 reflected (0xEDB88320), init and final xor
// 0xFFFFFFFF; crc32("123456789") = 0xCBF43926. Bitwise, no table (for small blocks checked rarely). No state: any
// thread.

#include <cstddef>
#include <cstdint>

namespace core_crc
{

// CRC-32 of `len` bytes at `data`, continued from `crc` (0 to start; the result of the previous block to go on, so
// crc32(crc32(0, a), b) equals the CRC of a followed by b). `data` may be nullptr when `len` is 0.
std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t len);

} // namespace core_crc
