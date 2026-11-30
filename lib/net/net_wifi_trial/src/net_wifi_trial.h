#pragma once

// Wi-Fi setup wizard trial (since 0.31.0, op. 2026-11-20, docs/contract.md section 26): one try of new station
// credentials from the configuration AP.  The station connects with them (Connecting); with an address the product
// stores them (Saving); stored, the device restarts after the page saw the result or after a fixed time (Restarting);
// any failure ends in Failed with its Reason and the stored settings return.  Pure logic without hardware or time
// source: src/net/wifi_trial.cpp feeds the station events and the clock.
//
// Threads: every function is pure or works on its own object; Trial has one owner, the net task (not thread-safe).

#include <cstddef>
#include <cstdint>

namespace wifi_trial
{

// Two handshake failures end the trial as a wrong password: IDF also reports 15 once on a weak link (op. 2026-11-20).
constexpr uint8_t kWrongPasswordHits = 2;
// Two reconnect scans without the SSID end the trial as "not found" (one scan may miss a beacon).
constexpr uint8_t kScanMisses = 2;
// Associated but no DHCP address after this time = "no address": a DHCP server answers within seconds.
constexpr uint32_t kNoAddressMs = 15000;
// Restart this long after the page first read the result: the page shows the countdown (op. 2026-11-20).
constexpr uint32_t kSeenRestartMs = 10000;
// Restart this long after the store when the page never read the result: a client rejoins in about 5-20 s after the AP
// follows the station's channel; 45 s = twice that, and the AP+STA hold time halves (op. 2026-11-20; 90 s before
// 0.32.0).
constexpr uint32_t kUnseenRestartMs = 45000;
// Channels a scan for the SSID covers (2.4 GHz, 1-14) and the margin of the deadline for the scan start.
constexpr uint32_t kScanChannels = 14;
constexpr uint32_t kDeadlineMarginMs = 1000;
// SSID length in bytes (IEEE 802.11) and the WPA2 passphrase limits (8-63 printable characters or 64 hex digits).
constexpr std::size_t kSsidMax = 32;
constexpr std::size_t kPassMin = 8;
constexpr std::size_t kPassMax = 63;
constexpr std::size_t kPskHexLength = 64;

enum class State : uint8_t
{
  Idle,
  Connecting,
  Saving,
  Restarting,
  Failed,
};

// Stage of a trial the page shows (since 0.32.0): joining the network, waiting for the address, storing, restarting.
enum class Stage : uint8_t
{
  None,
  Join,
  Address,
  Save,
  Restart,
};

enum class Reason : uint8_t
{
  None,
  WrongPassword,
  NotFound,
  NoAddress,
  Timeout,
  SaveFailed,
};

// Result of the input checks.
enum class Refusal : uint8_t
{
  None,
  Invalid,
};

// What the net task has to do after Trial::step.
struct Action
{
  bool drop_trial = false; // the trial failed: forget its credentials, reconnect with the stored settings (once)
  bool restart = false;    // stored: restart the device now
  // the connect to the mapped access point found no network: connect again by name (once per trial, since 0.32.0)
  bool connect_by_name = false;
};

// API names of the states and reasons: "idle" "connecting" "saving" "restarting" "failed"; "" "wrongPassword"
// "notFound" "noAddress" "timeout" "saveFailed".
const char *state_name(State s);
const char *reason_name(Reason r);
// API names of the stages: "" "join" "address" "save" "restart".
const char *stage_name(Stage s);

// The deadline of a trial: the station connect timeout, a scan of every channel, its margin and the DHCP wait.
uint32_t deadline_ms(uint32_t connect_timeout_ms, uint32_t scan_ms_per_channel);

// The SSID: 1-32 bytes, no control byte (below 0x20 or 0x7F).
Refusal check_ssid(const char *ssid, std::size_t length);
// The password: empty (open network), 8-63 printable ASCII characters, or 64 hex digits (a PSK).
Refusal check_password(const char *pass, std::size_t length);

// One trial.  Times are millisecond counters (wrap-safe differences).
class Trial
{
public:
  // Starts a trial at `now` with `deadline` ms to connect: only from Idle or Failed; false = one is already running.
  bool start(uint32_t now, uint32_t deadline);
  // The station lost or failed the connection with reason code `reason` (wifi_err_reason_t).
  void disconnected(uint16_t reason, uint32_t now);
  // A reconnect scan ended without the SSID.
  void scan_missed(uint32_t now);
  // The station associated with the AP.
  void associated(uint32_t now);
  // The station got an address: the credentials work, the product stores them.
  void got_ip(uint32_t now);
  // The product stored the credentials (`ok`) or failed to.
  void stored(bool ok, uint32_t now);
  // The page read the result while Restarting (the first read starts the short countdown).
  void seen(uint32_t now);
  // Advances the timeouts; the action for the net task.
  Action step(uint32_t now);
  // Seconds until the restart while Restarting, 0 otherwise.
  uint32_t restart_in_s(uint32_t now) const;
  // The running connect goes to the access point of the AP map (since 0.32.0): a "not found" disconnect of it is no
  // failure but one connect by name.
  void map_attempt();
  // Stage for the page: Connecting before association = Join, after = Address; Saving = Save; Restarting = Restart;
  // else None.
  Stage stage() const;
  // Milliseconds left of the stage at `now`: Join until the trial deadline, Address until kNoAddressMs after the
  // association, Restart until the restart; 0 otherwise and never below 0.
  uint32_t remaining_ms(uint32_t now) const;

  State state() const { return state_; }
  Reason reason() const { return reason_; }

private:
  void fail(Reason r);
  uint32_t restart_at() const;

  State state_ = State::Idle;
  Reason reason_ = Reason::None;
  uint32_t started_ = 0;
  uint32_t deadline_ = 0;
  uint32_t associated_at_ = 0;
  uint32_t stored_at_ = 0;
  uint32_t seen_at_ = 0;
  uint8_t handshake_hits_ = 0;
  uint8_t scan_misses_ = 0;
  bool associated_ = false;
  bool seen_ = false;
  bool dropped_ = true;
  bool map_attempt_ = false;     // the running connect goes to the mapped access point
  bool by_name_pending_ = false; // the next step asks for a connect by name
  bool by_name_done_ = false;    // the connect by name was asked (once per trial)
};

} // namespace wifi_trial
