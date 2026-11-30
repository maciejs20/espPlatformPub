#pragma once

// startupPortal discovery over mDNS / DNS-SD (hardware-free): the one-shot PTR query for the portal's service type and
// the check of an answer (RFC 1035 message format with name compression, RFC 6762 one-shot legacy query, RFC 6763
// service records).  The portal announces `_startup-portal._tcp.local` with a PTR answer, the SRV record of its
// instance (registration port, target host) and the A record of that host in the additional section (startupPortal
// src/discovery/index.js buildRecords(), answered by unicast to a query from a port other than 5353); the Node agent
// sends the same query (agent/index.cjs buildMdnsQuery()).  The portal task (src/net/startup_portal/) sends the query
// and receives the answers.
//
// Threads: pure functions, callable from any task; no heap, no recursion, a few dozen bytes of stack.

#include <cstddef>
#include <cstdint>

#include "portal_reg.h"

namespace portal_reg
{

// Service type the portal announces (startupPortal SERVICE_TYPE, agent MDNS_SERVICE).
inline constexpr char kMdnsService[] = "_startup-portal._tcp.local";
// mDNS IPv4 multicast group and port (RFC 6762 section 3), group in host order.
constexpr uint32_t kMdnsGroup = 0xE00000FBu;
constexpr uint16_t kMdnsPort = 5353;
// Bytes of the query: 12 header + 28 name + 2 type + 2 class.
constexpr size_t kMdnsQueryBytes = 44;

// Writes the query (id 0, one question: PTR, class IN, for kMdnsService) into `buf`.  Returns kMdnsQueryBytes; 0 when
// `buf` is null or `len` is below kMdnsQueryBytes.
size_t build_mdns_query(uint8_t *buf, size_t len);

// True for an address a discovered portal may have: RFC 1918 (10/8, 172.16/12, 192.168/16), host order.  Loopback is
// refused: an answer from the network never names this device.
bool mdns_address_valid(uint32_t ip);

// Reads the portal's registry from one received mDNS message of `len` bytes that came from `source_ip` (host order).
// The message must be a response; the first SRV record whose owner is an instance of kMdnsService
// ("<instance>._startup-portal._tcp.local", case-insensitive) in any section gives the port (1..65535) and the target
// host; the address is the A record (class IN) of that target in any section, else `source_ip` (the portal answers
// only in the sender's network).  The address must pass mdns_address_valid().  On success `out.host` holds the dotted
// address and `out.port` the port.  False for a truncated or malformed message (bad counts, a label over 63 bytes, a
// name over 255 bytes, a compression loop), no matching SRV record, port 0 or a refused address; `out` is then
// unchanged.
bool parse_mdns_answer(const uint8_t *msg, size_t len, uint32_t source_ip, RegistryUrl &out);

} // namespace portal_reg
