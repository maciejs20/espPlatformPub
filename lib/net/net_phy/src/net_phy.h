#pragma once

// Reading of the Ethernet PHY registers for the log of a link change (Z-724): the IEEE 802.3 clause 22 registers and
// the vendor registers of the LAN8720A (SMSC/Microchip LAN8720A/LAN8720Ai datasheet, section 4.2 "Register Map":
// 17 Mode Control/Status, 26 Symbol Error Counter, 29 Interrupt Source Flag, 31 PHY Special Control/Status).  From one
// read of the 32 registers it names the state the PHY is in after the link went down (its own power-down, isolate,
// loopback or reset; a remote fault; no signal on the cable; a signal without a link) and writes the registers that
// tell these apart as one log text.  The net task reads the registers once per link change and on request
// (src/net/net.cpp, Z-1024); this library only decodes them and holds the pure decisions of that read.
//
// Pure logic, no hardware and no shared state: callable from any task.

#include <cstddef>
#include <cstdint>

namespace net_phy
{

// Registers of one read: 0-31 (clause 22).
constexpr std::uint8_t kRegCount = 32;
// Register numbers used here.
constexpr std::uint8_t kBmcr = 0;    // basic control
constexpr std::uint8_t kBmsr = 1;    // basic status
constexpr std::uint8_t kAnlpar = 5;  // auto-negotiation link partner ability
constexpr std::uint8_t kMcsr = 17;   // LAN8720A mode control/status
constexpr std::uint8_t kSecr = 26;   // LAN8720A symbol error counter
constexpr std::uint8_t kIsfr = 29;   // LAN8720A interrupt source flags (cleared by the read)
constexpr std::uint8_t kPscsr = 31;  // LAN8720A PHY special control/status

// State of the PHY at the read, most specific first (link_hint() checks them in this order).
enum class LinkHint : std::uint8_t
{
  Up,            // BMSR link status set: the link is up at the read (a loss shorter than the read delay)
  Reset,         // BMCR soft reset still in progress
  PowerDown,     // BMCR power down: the PHY was switched off by a register write
  Isolated,      // BMCR isolate: the PHY is cut from the RMII interface
  Loopback,      // BMCR loopback or MCSR far loopback
  RemoteFault,   // BMSR remote fault or the partner's remote fault bit (ANLPAR)
  NoEnergy,      // MCSR ENERGYON clear: no signal on the cable (the far end stopped sending, cable open)
  ParallelFault, // ISFR parallel detection fault since the previous read
  SignalNoLink,  // a signal on the cable but no link (negotiation restarting, signal quality, RMII clock)
};

// True when the board's Ethernet has IEEE 802.3 clause-22 PHY registers to read: an Ethernet board whose interface is
// an RMII PHY.  The W5500 (`eth_spi`) has none: its MAC driver refuses every register but its own PHYCFGR and logs an
// error per refused read (Z-858), so on it nothing reads the registers.
constexpr bool clause22_readable(bool ethernet, bool eth_spi)
{
  return ethernet && !eth_spi;
}

// The state of the PHY from the registers of one read (`regs[kBmcr]` ... `regs[kPscsr]`).
LinkHint link_hint(const std::uint16_t (&regs)[kRegCount]);

// Short English name of `h` for the log ("up", "reset", "power-down", "isolated", "loopback", "remote fault",
// "no energy", "parallel detection fault", "signal without link").
const char *hint_name(LinkHint h);

// Speed and duplex the PHY resolved (PSCSR bits 4:2) as text: "10 half", "10 full", "100 half", "100 full", or "-"
// for any other value (negotiation not done).
const char *resolved_mode(std::uint16_t pscsr);

// Writes the registers that tell the states apart into `out` of `cap` bytes:
// "BMCR xxxx BMSR xxxx ANLPAR xxxx MCSR xxxx ISFR xxxx PSCSR xxxx (<mode>) SECR <n>" with four lower-case hex digits
// and the symbol error count in decimal.  false and `out` empty (when cap > 0) when the text does not fit.
bool format_regs(const std::uint16_t (&regs)[kRegCount], char *out, std::size_t cap);

// Bytes format_regs() needs at most, with the NUL.
constexpr std::size_t kRegsTextCap = 85;

// Reads of one register before a refusal counts (Z-1024): the esp_eth link check (esp_timer task, every 2 s) reads
// the PHY without a lock shared with other readers, and the internal EMAC refuses a read that finds the MDIO bus busy
// at entry (ESP_ERR_INVALID_STATE, "phy is busy").  One more read after a short pause gets past such a collision.
constexpr std::uint8_t kReadAttempts = 2;

// True when the read of one register is repeated: the previous attempt (`attempt`, from 1) was refused because the
// MDIO bus was busy (`busy`) and fewer than kReadAttempts attempts were made.  Any other refusal is final.
constexpr bool retry_read(bool busy, std::uint8_t attempt)
{
  return busy && attempt < kReadAttempts;
}

// True when the on-demand read asked as number `asked` is answered: the net task finished read number `done` (counters
// that wrap; a read finished at or after the request answers it).
constexpr bool request_answered(std::uint32_t done, std::uint32_t asked)
{
  return static_cast<std::int32_t>(done - asked) >= 0;
}

} // namespace net_phy
