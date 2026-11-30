#pragma once

// Offer of the Wi-Fi setup wizard (since 0.31.0, op. 2026-11-20, docs/contract.md section 26): the field apSetup of
// GET /api/auth.  Pure function without hardware; src/web/wifi_setup.cpp gathers the inputs.
//
// Threads: pure, any task.

namespace ap_setup
{

// Inputs of the offer.
struct Offer
{
  bool on_ap = false;               // the request arrived on the configuration AP
  bool board_wifi = false;          // the board's Wi-Fi station may be the uplink (board::kNetOffer.wifi)
  bool uplink_wifi_or_none = false; // the decided uplink is the Wi-Fi station, or none is decided yet
  bool uplink_up = false;           // the uplink has an address
  bool trial_running = false;       // a Wi-Fi setup trial is not idle (connecting, saving, restarting or failed)
};

// True when the page offers the wizard: on the AP, with a station that may be the uplink, and either without an
// uplink address or with a trial whose result the page has to show.
bool offered(const Offer &in);

} // namespace ap_setup
