#pragma once

// Address texts of the net module without Arduino String (Z-515): the IPAddress and MAC reads of the Arduino network
// classes written straight into the fixed buffers of the snapshot and the log (lib/net/net_text).  A failed String
// allocation of IPAddress::toString() or macAddress() gave a null text and a crash on a board short of internal RAM.
//
// Threads: net task only (the Arduino network API is called there; these helpers only format).

#include <IPAddress.h>

#include <cstddef>
#include <cstdint>

namespace net::internal
{

// Writes the dotted text of IPv4 `ip` into `out` of `cap` bytes (at least net_text::kIpv4Cap; empty otherwise).
void ip_text(const IPAddress &ip, char *out, std::size_t cap);

// True when `ip` is 0.0.0.0 (no address).
bool ip_unset(const IPAddress &ip);

// Writes the MAC text of the 6 bytes at `mac` into `out` of `cap` bytes (at least net_text::kMacCap); empty when `mac`
// is nullptr (no address).
void mac_text(const std::uint8_t *mac, char *out, std::size_t cap);

} // namespace net::internal
