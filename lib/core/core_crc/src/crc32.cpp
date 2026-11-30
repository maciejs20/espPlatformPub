// Bitwise CRC-32 (crc32.h). Pure function, any thread.

#include "crc32.h"

namespace core_crc
{

namespace
{

// Reflected IEEE 802.3 polynomial.
constexpr std::uint32_t kPoly = 0xEDB88320u;

} // namespace

// Eight shift steps per byte; the mask term adds the polynomial when the low bit is set, without a branch.
std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t len)
{
  const auto *p = static_cast<const std::uint8_t *>(data);
  crc = ~crc;
  for (std::size_t i = 0; i < len; ++i)
  {
    crc ^= p[i];
    for (int bit = 0; bit < 8; ++bit)
    {
      crc = (crc >> 1) ^ (kPoly & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

} // namespace core_crc
