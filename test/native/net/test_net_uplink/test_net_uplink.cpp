// Tests of lib/net/net_uplink: setting texts and API names, `auto` decided once at boot (Ethernet within 5 s, else
// Wi-Fi, no failover), `fallback` AP timing (5 min offline, at once without an SSID, off after the grace time without
// clients; kept on while the admin password is not set), `service` only at boot with factory settings and no Ethernet address after 60 s (never later), `off`,
// boards with one link, and the restart decision.

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "net_uplink.h"

using net_uplink::Actions;
using net_uplink::ApMode;
using net_uplink::Input;
using net_uplink::Link;
using net_uplink::LinkState;
using net_uplink::Planner;
using net_uplink::Timing;
using net_uplink::Uplink;

namespace
{

// The firmware times (cfg::kNetAutoEthWaitMs, kWifiApFallbackMs, kApShutdownGraceMs, kServiceModeEthWaitMs).
constexpr uint32_t kAutoWait = 5000;
constexpr uint32_t kFallback = 5u * 60u * 1000u;
constexpr uint32_t kGrace = 60000;
constexpr uint32_t kServiceWait = 60000;

// Timing with the firmware values.
Timing timing()
{
  Timing t;
  t.auto_eth_wait_ms = kAutoWait;
  t.ap_fallback_ms = kFallback;
  t.ap_grace_ms = kGrace;
  t.service_eth_wait_ms = kServiceWait;
  return t;
}

// Input of a Wi-Fi-only board (Waveshare, devkit) with a configured network, at `now`.
Input wifi_board(uint32_t now)
{
  Input in;
  in.uplink = Uplink::Wifi;
  in.ap_mode = ApMode::Fallback;
  in.board_wifi = true;
  in.sta = LinkState::Connecting;
  in.sta_configured = true;
  in.now_ms = now;
  in.loaded_from_nvs = true;
  return in;
}

// Input of a board with Ethernet and Wi-Fi, setting `auto`, Ethernet down, at `now`.
Input dual_board(uint32_t now)
{
  Input in = wifi_board(now);
  in.uplink = Uplink::Auto;
  in.board_eth = true;
  in.eth = LinkState::Down;
  return in;
}

// Input of an Ethernet-only board with `service` and factory settings, Ethernet down, at `now`.
Input eth_board(uint32_t now)
{
  Input in;
  in.uplink = Uplink::Eth;
  in.ap_mode = ApMode::Service;
  in.board_eth = true;
  in.eth = LinkState::Down;
  in.now_ms = now;
  in.loaded_from_nvs = false;
  return in;
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Setting texts: every value and a refused one (nullptr, empty, other case).
void test_parse_settings()
{
  Uplink u = Uplink::Wifi;
  TEST_ASSERT_TRUE(net_uplink::parse_uplink("auto", u));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Uplink::Auto), static_cast<int>(u));
  TEST_ASSERT_TRUE(net_uplink::parse_uplink("eth", u));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Uplink::Eth), static_cast<int>(u));
  TEST_ASSERT_TRUE(net_uplink::parse_uplink("wifi", u));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Uplink::Wifi), static_cast<int>(u));
  TEST_ASSERT_FALSE(net_uplink::parse_uplink("WIFI", u));
  TEST_ASSERT_FALSE(net_uplink::parse_uplink("", u));
  TEST_ASSERT_FALSE(net_uplink::parse_uplink(nullptr, u));
  ApMode a = ApMode::Off;
  TEST_ASSERT_TRUE(net_uplink::parse_ap_mode("fallback", a));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ApMode::Fallback), static_cast<int>(a));
  TEST_ASSERT_TRUE(net_uplink::parse_ap_mode("service", a));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ApMode::Service), static_cast<int>(a));
  TEST_ASSERT_TRUE(net_uplink::parse_ap_mode("off", a));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ApMode::Off), static_cast<int>(a));
  TEST_ASSERT_FALSE(net_uplink::parse_ap_mode("on", a));
  TEST_ASSERT_FALSE(net_uplink::parse_ap_mode(nullptr, a));
}

// API names of the links and link states.
void test_api_names()
{
  TEST_ASSERT_EQUAL_STRING("none", net_uplink::link_name(Link::None));
  TEST_ASSERT_EQUAL_STRING("wifi_sta", net_uplink::link_name(Link::WifiSta));
  TEST_ASSERT_EQUAL_STRING("wifi_ap", net_uplink::link_name(Link::WifiAp));
  TEST_ASSERT_EQUAL_STRING("eth", net_uplink::link_name(Link::Eth));
  TEST_ASSERT_EQUAL_STRING("unused", net_uplink::link_state_name(LinkState::Unused));
  TEST_ASSERT_EQUAL_STRING("down", net_uplink::link_state_name(LinkState::Down));
  TEST_ASSERT_EQUAL_STRING("connecting", net_uplink::link_state_name(LinkState::Connecting));
  TEST_ASSERT_EQUAL_STRING("no_ip", net_uplink::link_state_name(LinkState::NoIp));
  TEST_ASSERT_EQUAL_STRING("up", net_uplink::link_state_name(LinkState::Up));
}

// Wi-Fi-only board: the station is the uplink at once (also for `auto` and `eth`), Ethernet never runs.
void test_wifi_board_uplink()
{
  const Uplink settings[] = {Uplink::Wifi, Uplink::Auto, Uplink::Eth};
  for (const Uplink u : settings)
  {
    Planner p(timing());
    Input in = wifi_board(0);
    in.uplink = u;
    const Actions a = p.step(in);
    TEST_ASSERT_TRUE(a.decided);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::WifiSta), static_cast<int>(a.uplink));
    TEST_ASSERT_TRUE(a.run_sta);
    TEST_ASSERT_FALSE(a.run_eth);
    TEST_ASSERT_FALSE(a.uplink_up);
    TEST_ASSERT_FALSE(a.service_mode);
  }
}

// `auto`: undecided before 5 s with Ethernet running and the station not started; PHY link at 4999 ms = Ethernet.
void test_auto_eth_link_within_wait()
{
  Planner p(timing());
  Actions a = p.step(dual_board(0));
  TEST_ASSERT_FALSE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::None), static_cast<int>(a.uplink));
  TEST_ASSERT_TRUE(a.run_eth);
  TEST_ASSERT_FALSE(a.run_sta);
  Input in = dual_board(kAutoWait - 1);
  in.eth = LinkState::NoIp;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  TEST_ASSERT_TRUE(a.run_eth);
  TEST_ASSERT_FALSE(a.run_sta);
}

// `auto`: no PHY link at 4999 ms keeps waiting, at 5000 ms Wi-Fi; a later Ethernet link changes nothing (no failover).
void test_auto_wifi_after_wait_no_failover()
{
  Planner p(timing());
  TEST_ASSERT_FALSE(p.step(dual_board(kAutoWait - 1)).decided);
  Actions a = p.step(dual_board(kAutoWait));
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::WifiSta), static_cast<int>(a.uplink));
  TEST_ASSERT_TRUE(a.run_sta);
  TEST_ASSERT_FALSE(a.run_eth);
  Input in = dual_board(kAutoWait + 1000);
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  a = p.step(in);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::WifiSta), static_cast<int>(a.uplink));
  TEST_ASSERT_FALSE(a.run_eth);
}

// `auto` on Ethernet: losing the Ethernet link later does not switch to Wi-Fi.
void test_auto_eth_no_failover_to_wifi()
{
  Planner p(timing());
  Input in = dual_board(1000);
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  Actions a = p.step(in);
  TEST_ASSERT_TRUE(a.uplink_up);
  in = dual_board(kFallback);
  a = p.step(in);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  TEST_ASSERT_FALSE(a.run_sta);
  TEST_ASSERT_FALSE(a.uplink_up);
}

// Fixed settings on a board with both links: `eth` and `wifi` are decided at once, without the 5 s wait.
void test_fixed_settings_dual_board()
{
  Planner pe(timing());
  Input in = dual_board(0);
  in.uplink = Uplink::Eth;
  Actions a = pe.step(in);
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  Planner pw(timing());
  in.uplink = Uplink::Wifi;
  a = pw.step(in);
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::WifiSta), static_cast<int>(a.uplink));
  TEST_ASSERT_FALSE(a.run_eth);
}

// `fallback`: no AP at exactly 5 min offline, AP 1 ms later; it stays on while the station keeps retrying.
void test_fallback_after_offline_time()
{
  Planner p(timing());
  TEST_ASSERT_FALSE(p.step(wifi_board(0)).run_ap);
  TEST_ASSERT_FALSE(p.step(wifi_board(kFallback)).run_ap);
  TEST_ASSERT_TRUE(p.step(wifi_board(kFallback + 1)).run_ap);
  TEST_ASSERT_TRUE(p.step(wifi_board(kFallback + 100000)).run_ap);
}

// `fallback`: the offline time starts again at a lost connection and at restart_offline() (settings change).
void test_fallback_time_restarts()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.sta = LinkState::Up;
  TEST_ASSERT_TRUE(p.step(in).uplink_up);
  const uint32_t lost = 200000;
  TEST_ASSERT_FALSE(p.step(wifi_board(lost)).run_ap);
  TEST_ASSERT_FALSE(p.step(wifi_board(lost + kFallback)).run_ap);
  TEST_ASSERT_TRUE(p.step(wifi_board(lost + kFallback + 1)).run_ap);
  Planner q(timing());
  q.restart_offline(100000);
  TEST_ASSERT_FALSE(q.step(wifi_board(100000 + kFallback)).run_ap);
  TEST_ASSERT_TRUE(q.step(wifi_board(100000 + kFallback + 1)).run_ap);
}

// `fallback`: without a configured network the AP runs at once.
void test_fallback_without_ssid()
{
  Planner p(timing());
  Input in = wifi_board(0);
  in.sta_configured = false;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
}

// `fallback`: the AP goes off only after the grace time (60 s, not at exactly 60 s) after the uplink came up.
void test_fallback_ap_off_after_grace()
{
  Planner p(timing());
  TEST_ASSERT_TRUE(p.step(wifi_board(kFallback + 1)).run_ap);
  const uint32_t up = kFallback + 10000;
  Input in = wifi_board(up);
  in.sta = LinkState::Up;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = up + kGrace;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = up + kGrace + 1;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
  in.now_ms += 100000;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// `fallback` without the admin password (op. 2026-11-02): the AP runs at once, also with the uplink up from the
// start, and stays on long after any grace or offline time.
void test_fallback_ap_on_without_admin()
{
  Planner p(timing());
  Input in = wifi_board(0);
  in.admin_set = false;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.sta = LinkState::Up;
  in.now_ms = 1000;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = 1000 + kGrace + 1;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = 1000 + kFallback + kGrace + 100000;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
}

// `fallback`: the admin password set while the uplink is up starts the grace time then: the AP stays at exactly the
// grace time, goes off just above it.
void test_fallback_admin_set_while_up()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.admin_set = false;
  in.sta = LinkState::Up;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  const uint32_t set = 200000;
  in.now_ms = set;
  in.admin_set = true;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = set + kGrace - 1;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = set + kGrace;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = set + kGrace + 1;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
  in.now_ms += 100000;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// `fallback`: the uplink lost before the grace time ends keeps the AP on; the grace time starts again when the uplink
// comes back (the admin password set meanwhile).
void test_fallback_uplink_lost_before_grace()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.admin_set = false;
  in.sta = LinkState::Up;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.admin_set = true;
  in.now_ms = 10000;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.sta = LinkState::Connecting;
  in.now_ms = 10000 + kGrace / 2;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = 10000 + kGrace + 1;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  const uint32_t back = 10000 + kGrace + 5000;
  in.sta = LinkState::Up;
  in.now_ms = back;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = back + kGrace;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = back + kGrace + 1;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// `service` and `off` ignore the admin password: `off` never runs the AP, `service` (saved settings, not entered)
// runs none while Ethernet has its address.
void test_admin_unset_other_modes()
{
  Planner p(timing());
  Input in = wifi_board(kFallback + 1);
  in.admin_set = false;
  in.ap_mode = ApMode::Off;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
  Planner q(timing());
  Input e = eth_board(1000);
  e.admin_set = false;
  e.loaded_from_nvs = true;
  e.eth = LinkState::Up;
  e.eth_has_ip = true;
  TEST_ASSERT_FALSE(q.step(e).run_ap);
}

// `fallback`: a station that is up before the offline time never starts the AP.
void test_fallback_connected_no_ap()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.sta = LinkState::Up;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
  in.now_ms = kFallback + 100000;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// `off`: no AP, neither after the offline time nor without a configured network.
void test_ap_off()
{
  Planner p(timing());
  Input in = wifi_board(kFallback + 1);
  in.ap_mode = ApMode::Off;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
  in.sta_configured = false;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// Manual request: the AP starts at once while the uplink is down (`fallback` and `service` not entered), the grace
// rule turns it off after the uplink came back, and the request is then done.
void test_ap_requested()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.ap_requested = true;
  Actions a = p.step(in);
  TEST_ASSERT_TRUE(a.run_ap);
  TEST_ASSERT_FALSE(ap_request_done(true, a));
  const uint32_t up = 20000;
  in.now_ms = up;
  in.sta = LinkState::Up;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.run_ap);
  in.now_ms = up + kGrace;
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.now_ms = up + kGrace + 1;
  a = p.step(in);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_TRUE(ap_request_done(true, a));
  TEST_ASSERT_FALSE(ap_request_done(false, a));
  Planner q(timing());
  Input s = wifi_board(1000);
  s.ap_mode = ApMode::Service;
  s.ap_requested = true;
  TEST_ASSERT_TRUE(q.step(s).run_ap);
}

// Manual request with `off`: ignored, and done at once.
void test_ap_requested_off()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.ap_mode = ApMode::Off;
  in.ap_requested = true;
  const Actions a = p.step(in);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_TRUE(ap_request_done(true, a));
}

// `service`: factory settings and no Ethernet address: no service mode at 59999 ms, service mode at 60000 ms with the
// AP on and Ethernet still running; it stays when Ethernet gets an address later.
void test_service_entered_at_boot()
{
  Planner p(timing());
  Actions a = p.step(eth_board(kServiceWait - 1));
  TEST_ASSERT_FALSE(a.service_mode);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  a = p.step(eth_board(kServiceWait));
  TEST_ASSERT_TRUE(a.service_mode);
  TEST_ASSERT_TRUE(a.run_ap);
  TEST_ASSERT_TRUE(a.run_eth);
  Input in = eth_board(kServiceWait + 1000);
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.service_mode);
  TEST_ASSERT_TRUE(a.run_ap);
  TEST_ASSERT_TRUE(a.uplink_up);
}

// `service`: an Ethernet address before the wait ends the decision: no service mode, also when the address is lost
// later and the wait time has passed (never entered later).
void test_service_not_entered_with_address()
{
  Planner p(timing());
  Input in = eth_board(10000);
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  TEST_ASSERT_FALSE(p.step(in).service_mode);
  Actions a = p.step(eth_board(kServiceWait + kFallback));
  TEST_ASSERT_FALSE(a.service_mode);
  TEST_ASSERT_FALSE(a.run_ap);
}

// `service`: settings from NVS never give service mode (also after the wait without an address).
void test_service_not_entered_with_saved_settings()
{
  Planner p(timing());
  Input in = eth_board(0);
  in.loaded_from_nvs = true;
  TEST_ASSERT_FALSE(p.step(in).service_mode);
  in.now_ms = kServiceWait * 2;
  in.loaded_from_nvs = false;
  TEST_ASSERT_FALSE(p.step(in).service_mode);
}

// `service` on a board without Ethernet (refused by validation) or `fallback` on an Ethernet board: no service mode.
void test_service_only_ethernet_and_setting()
{
  Planner p(timing());
  Input in = wifi_board(kServiceWait);
  in.ap_mode = ApMode::Service;
  in.loaded_from_nvs = false;
  Actions a = p.step(in);
  TEST_ASSERT_FALSE(a.service_mode);
  TEST_ASSERT_FALSE(a.run_ap);
  Planner q(timing());
  Input e = eth_board(kServiceWait);
  e.ap_mode = ApMode::Fallback;
  TEST_ASSERT_FALSE(q.step(e).service_mode);
}

// Restart decision: either setting changed from its boot value.
void test_restart_needed()
{
  TEST_ASSERT_FALSE(net_uplink::restart_needed(Uplink::Wifi, ApMode::Fallback, Uplink::Wifi, ApMode::Fallback));
  TEST_ASSERT_TRUE(net_uplink::restart_needed(Uplink::Wifi, ApMode::Fallback, Uplink::Auto, ApMode::Fallback));
  TEST_ASSERT_TRUE(net_uplink::restart_needed(Uplink::Wifi, ApMode::Fallback, Uplink::Wifi, ApMode::Off));
  TEST_ASSERT_TRUE(net_uplink::restart_needed(Uplink::Eth, ApMode::Service, Uplink::Wifi, ApMode::Off));
}


// `service` decision with DHCP: an address within the wait decides "normal" at once (service_decided, no service).
void test_service_decided_with_dhcp()
{
  Planner p(timing());
  Input in = eth_board(0);
  Actions a = p.step(in);
  TEST_ASSERT_FALSE(a.service_decided);
  in.now_ms = 3000;
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.service_decided);
  TEST_ASSERT_FALSE(a.service_mode);
}

// `service` decision without DHCP: undecided until 60 s (59 999 ms still waits), then service mode.
void test_service_decided_without_dhcp()
{
  Planner p(timing());
  Input in = eth_board(kServiceWait - 1);
  in.eth = LinkState::NoIp;
  Actions a = p.step(in);
  TEST_ASSERT_FALSE(a.service_decided);
  in.now_ms = kServiceWait;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.service_decided);
  TEST_ASSERT_TRUE(a.service_mode);
}

// Wi-Fi boards and saved settings: decided on the first pass, no service mode.
void test_service_decided_at_once_otherwise()
{
  Planner p(timing());
  const Actions a = p.step(wifi_board(0));
  TEST_ASSERT_TRUE(a.service_decided);
  TEST_ASSERT_FALSE(a.service_mode);
  Planner q(timing());
  Input e = eth_board(0);
  e.loaded_from_nvs = true;
  TEST_ASSERT_TRUE(q.step(e).service_decided);
}

// NS-2: a saved address change is covered by an OM bind of it, applied at once online, or kept for the connection.
void test_address_apply()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(net_uplink::AddressApply::Covered),
                        static_cast<int>(net_uplink::address_apply(true, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(net_uplink::AddressApply::Covered),
                        static_cast<int>(net_uplink::address_apply(true, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(net_uplink::AddressApply::ApplyNow),
                        static_cast<int>(net_uplink::address_apply(false, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(net_uplink::AddressApply::Pending),
                        static_cast<int>(net_uplink::address_apply(false, false)));
}

// Restart on save: uplink setting changed always; a network save only in service mode.
void test_restart_on_save()
{
  TEST_ASSERT_FALSE(net_uplink::restart_on_save(false, true, false));
  TEST_ASSERT_TRUE(net_uplink::restart_on_save(true, true, false));
  TEST_ASSERT_FALSE(net_uplink::restart_on_save(true, false, false));
  TEST_ASSERT_TRUE(net_uplink::restart_on_save(false, true, true));
}

// Ethernet link state and fault names.
void test_eth_link_state()
{
  // State as an int for the assertions.
  const auto state = [](bool started, bool link, bool ip)
  {
    return static_cast<int>(net_uplink::eth_link_state(started, link, ip));
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LinkState::Unused), state(false, true, true));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LinkState::Down), state(true, false, true));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LinkState::NoIp), state(true, true, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LinkState::Up), state(true, true, true));
  TEST_ASSERT_EQUAL_STRING("none", net_uplink::link_fault_name(net_uplink::LinkFault::None));
  TEST_ASSERT_EQUAL_STRING("phy_not_found", net_uplink::link_fault_name(net_uplink::LinkFault::PhyNotFound));
}

// Network mode of the status: an Ethernet uplink never reports a Wi-Fi state (eth with an address, else the AP or
// connecting), a Wi-Fi uplink the station; off wins; the API names ("?" for a value outside the enum).
void test_net_mode()
{
  using net_uplink::ModeInput;
  using net_uplink::NetMode;
  // Mode as an int for the assertions.
  const auto mode = [](bool off, bool eth, bool eth_ip, bool sta, bool ap)
  {
    ModeInput in;
    in.off = off;
    in.eth_uplink = eth;
    in.eth_has_ip = eth_ip;
    in.sta_up = sta;
    in.ap_active = ap;
    return static_cast<int>(net_uplink::net_mode(in));
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Eth), mode(false, true, true, false, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Eth), mode(false, true, true, false, true));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Connecting), mode(false, true, false, false, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Connecting), mode(false, true, false, true, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Ap), mode(false, true, false, false, true));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Sta), mode(false, false, true, true, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Ap), mode(false, false, false, false, true));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Connecting), mode(false, false, false, false, false));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetMode::Off), mode(true, true, true, true, true));
  TEST_ASSERT_EQUAL_STRING("eth", net_uplink::net_mode_name(NetMode::Eth));
  TEST_ASSERT_EQUAL_STRING("connecting", net_uplink::net_mode_name(NetMode::Connecting));
  TEST_ASSERT_EQUAL_STRING("off", net_uplink::net_mode_name(NetMode::Off));
  TEST_ASSERT_EQUAL_STRING("sta", net_uplink::net_mode_name(NetMode::Sta));
  TEST_ASSERT_EQUAL_STRING("ap", net_uplink::net_mode_name(NetMode::Ap));
  TEST_ASSERT_EQUAL_STRING("?", net_uplink::net_mode_name(static_cast<NetMode>(99)));
}

// Ethernet start retry: first attempt at once, then one per gap (boundary below, at and above it, across the
// millis() wrap), giving up after the last allowed failure.
void test_eth_retry()
{
  using net_uplink::EthRetry;
  // Decision as an int for the assertions (3 attempts, 5000 ms apart).
  const auto r = [](uint8_t failures, uint32_t last, uint32_t now)
  {
    return static_cast<int>(net_uplink::eth_retry(failures, last, now, 3, 5000));
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Try), r(0, 0, 0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Wait), r(1, 1000, 5999));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Try), r(1, 1000, 6000));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Try), r(2, 1000, 6001));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Wait), r(2, 0xFFFFF000u, 100));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::Try), r(2, 0xFFFFF000u, 0x00000F88u));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::GiveUp), r(3, 1000, 100000));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EthRetry::GiveUp), r(4, 1000, 100000));
}

// Board without the AP radio (feature `wifi` off): service mode is entered at 60000 ms like on an Ethernet
// board with Wi-Fi, but the AP never runs, not on a manual request either; the request is then done at once.
void test_service_without_ap()
{
  Planner p(timing());
  Input in = eth_board(kServiceWait);
  in.board_ap = false;
  Actions a = p.step(in);
  TEST_ASSERT_TRUE(a.service_mode);
  TEST_ASSERT_TRUE(a.service_decided);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_TRUE(a.run_eth);
  in.now_ms = kServiceWait + 1000;
  in.ap_requested = true;
  a = p.step(in);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_TRUE(net_uplink::ap_request_done(true, a));
}

// ap_only on a board without the AP radio leaves the actions unchanged (the Ethernet uplink keeps running).
void test_ap_only_without_ap()
{
  Actions up;
  up.decided = true;
  up.service_decided = true;
  up.uplink = Link::Eth;
  up.uplink_up = true;
  up.run_eth = true;
  const Actions a = net_uplink::ap_only(up, false);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_TRUE(a.run_eth);
  TEST_ASSERT_TRUE(a.uplink_up);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
}

// Ethernet RMII board without the Wi-Fi radio (KC868-A8: one EthRmii interface, feature `wifi` off), setting `eth`:
// the lease makes Ethernet the uplink at once with no station and no AP; a link loss keeps Ethernet as the uplink
// (no other link to fail over to) and the driver running, and the next lease brings the uplink back.
void test_rmii_board_without_radio()
{
  Planner p(timing());
  Input in = eth_board(1000);
  in.board_ap = false;
  in.loaded_from_nvs = true;
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  Actions a = p.step(in);
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  TEST_ASSERT_TRUE(a.uplink_up);
  TEST_ASSERT_TRUE(a.run_eth);
  TEST_ASSERT_FALSE(a.run_sta);
  TEST_ASSERT_FALSE(a.run_ap);
  TEST_ASSERT_FALSE(a.service_mode);
  in.now_ms = 2000;
  in.eth = LinkState::Down;
  in.eth_has_ip = false;
  a = p.step(in);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Link::Eth), static_cast<int>(a.uplink));
  TEST_ASSERT_FALSE(a.uplink_up);
  TEST_ASSERT_TRUE(a.run_eth);
  TEST_ASSERT_FALSE(a.run_sta);
  TEST_ASSERT_FALSE(a.run_ap);
  in.now_ms = 3000;
  in.eth = LinkState::Up;
  in.eth_has_ip = true;
  a = p.step(in);
  TEST_ASSERT_TRUE(a.uplink_up);
  TEST_ASSERT_FALSE(a.run_ap);
}

// EthLog: nothing before the driver runs; at start without a cable only the wait line; it repeats at 60000 ms, not
// at 59999; link up repeats it at once (state change); the lease gives GotIp and ends the wait; link down gives
// LinkDown, LostIp and the wait line; a stopped driver resets the tracker (the next start reports the wait again).
void test_eth_log()
{
  using net_uplink::EthLog;
  constexpr uint32_t kRepeat = 60000;
  EthLog log;
  TEST_ASSERT_EQUAL_UINT8(0, log.step(false, false, false, 0, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthNoAddress, log.step(true, false, false, 1000, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(0, log.step(true, false, false, 1000 + kRepeat - 1, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthNoAddress, log.step(true, false, false, 1000 + kRepeat, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthLinkUp | net_uplink::kEthNoAddress,
                          log.step(true, true, false, 70000, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(0, log.step(true, true, false, 70250, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthGotIp, log.step(true, true, true, 72000, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(0, log.step(true, true, true, 72000 + 2 * kRepeat, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthLinkDown | net_uplink::kEthLostIp | net_uplink::kEthNoAddress,
                          log.step(true, false, false, 300000, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(0, log.step(false, false, false, 300250, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthNoAddress, log.step(true, false, false, 300500, kRepeat));
  // Lost lease with the link still up: LostIp and the wait line; wrap-safe repeat across the millis() overflow.
  EthLog wrap;
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthLinkUp | net_uplink::kEthGotIp,
                          wrap.step(true, true, true, 0xFFFF0000u, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthLostIp | net_uplink::kEthNoAddress,
                          wrap.step(true, true, false, 0xFFFFF000u, kRepeat));
  TEST_ASSERT_EQUAL_UINT8(net_uplink::kEthNoAddress, wrap.step(true, true, false, 0xFFFFF000u + kRepeat, kRepeat));
}

// Runs every test of the net_uplink library.
// ap_only: from a running Wi-Fi uplink and from an undecided `auto` boot, only the AP runs, nothing waits and
// service mode stays off.
void test_ap_only()
{
  Actions up;
  up.decided = true;
  up.service_decided = true;
  up.uplink = Link::WifiSta;
  up.uplink_up = true;
  up.run_sta = true;
  up.run_eth = true;
  const Actions a = net_uplink::ap_only(up);
  TEST_ASSERT_TRUE(a.run_ap);
  TEST_ASSERT_FALSE(a.run_sta);
  TEST_ASSERT_FALSE(a.run_eth);
  TEST_ASSERT_EQUAL(Link::None, a.uplink);
  TEST_ASSERT_FALSE(a.uplink_up);
  TEST_ASSERT_TRUE(a.decided);
  TEST_ASSERT_TRUE(a.service_decided);
  TEST_ASSERT_FALSE(a.service_mode);
  Actions waiting;
  waiting.service_mode = true;
  const Actions b = net_uplink::ap_only(waiting);
  TEST_ASSERT_TRUE(b.decided);
  TEST_ASSERT_TRUE(b.service_decided);
  TEST_ASSERT_FALSE(b.service_mode);
  TEST_ASSERT_TRUE(b.run_ap);
}

// Runs the tests of this suite.
// The AP passphrase is the admin password from 8 characters on (7 open, 8 keyed); nullptr and empty are open.
void test_ap_passphrase()
{
  TEST_ASSERT_NULL(net_uplink::ap_passphrase(nullptr));
  TEST_ASSERT_NULL(net_uplink::ap_passphrase(""));
  TEST_ASSERT_NULL(net_uplink::ap_passphrase("1234567"));
  TEST_ASSERT_EQUAL_STRING("12345678", net_uplink::ap_passphrase("12345678"));
  TEST_ASSERT_EQUAL_STRING("123456789", net_uplink::ap_passphrase("123456789"));
}

// Wi-Fi setup trial (0.31.0): ap_hold keeps the AP after the uplink came up, past the grace time; without it the
// grace rule turns the AP off.
void test_ap_hold_keeps_ap_with_uplink_up()
{
  Planner p(timing());
  TEST_ASSERT_TRUE(p.step(wifi_board(kFallback + 1)).run_ap);
  const uint32_t up = kFallback + 10000;
  Input in = wifi_board(up + kGrace + 1);
  in.sta = LinkState::Up;
  in.ap_hold = true;
  Input first = wifi_board(up);
  first.sta = LinkState::Up;
  first.ap_hold = true;
  TEST_ASSERT_TRUE(p.step(first).run_ap);
  TEST_ASSERT_TRUE(p.step(in).run_ap);
  in.ap_hold = false;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// ap_hold never starts the AP in the mode `off`.
void test_ap_hold_off_mode()
{
  Planner p(timing());
  Input in = wifi_board(1000);
  in.ap_mode = ApMode::Off;
  in.ap_hold = true;
  TEST_ASSERT_FALSE(p.step(in).run_ap);
}

// A2-01: a password change on a keyed running AP restarts it at once (other key, or a short password = open).
void test_rekey_password_change_now()
{
  TEST_ASSERT_TRUE(net_uplink::Rekey::Now == net_uplink::ap_rekey(true, "12345678", "abcdefgh"));
  TEST_ASSERT_TRUE(net_uplink::Rekey::Now == net_uplink::ap_rekey(true, "12345678", "1234567"));
}

// The same passphrase (same password, or two passwords too short for WPA2) needs nothing.
void test_rekey_unchanged_none()
{
  TEST_ASSERT_TRUE(net_uplink::Rekey::None == net_uplink::ap_rekey(true, "12345678", "12345678"));
  TEST_ASSERT_TRUE(net_uplink::Rekey::None == net_uplink::ap_rekey(true, "", "1234567"));
}

// A stopped AP needs nothing: its next start reads the new password.
void test_rekey_ap_off_none()
{
  TEST_ASSERT_TRUE(net_uplink::Rekey::None == net_uplink::ap_rekey(false, "", "12345678"));
  TEST_ASSERT_TRUE(net_uplink::Rekey::None == net_uplink::ap_rekey(false, "12345678", "abcdefgh"));
}

// D-18 amended (op. 2026-11-20): the first key on an open running AP waits for the next AP start.
void test_rekey_first_key_deferred()
{
  TEST_ASSERT_TRUE(net_uplink::Rekey::Defer == net_uplink::ap_rekey(true, "", "12345678"));
  TEST_ASSERT_TRUE(net_uplink::Rekey::Defer == net_uplink::ap_rekey(true, "1234567", "12345678"));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_settings);
  RUN_TEST(test_api_names);
  RUN_TEST(test_wifi_board_uplink);
  RUN_TEST(test_auto_eth_link_within_wait);
  RUN_TEST(test_auto_wifi_after_wait_no_failover);
  RUN_TEST(test_auto_eth_no_failover_to_wifi);
  RUN_TEST(test_fixed_settings_dual_board);
  RUN_TEST(test_fallback_after_offline_time);
  RUN_TEST(test_fallback_time_restarts);
  RUN_TEST(test_fallback_without_ssid);
  RUN_TEST(test_fallback_ap_off_after_grace);
  RUN_TEST(test_fallback_ap_on_without_admin);
  RUN_TEST(test_fallback_admin_set_while_up);
  RUN_TEST(test_fallback_uplink_lost_before_grace);
  RUN_TEST(test_admin_unset_other_modes);
  RUN_TEST(test_fallback_connected_no_ap);
  RUN_TEST(test_ap_off);
  RUN_TEST(test_ap_requested);
  RUN_TEST(test_ap_requested_off);
  RUN_TEST(test_service_entered_at_boot);
  RUN_TEST(test_service_not_entered_with_address);
  RUN_TEST(test_service_not_entered_with_saved_settings);
  RUN_TEST(test_service_only_ethernet_and_setting);
  RUN_TEST(test_restart_needed);
  RUN_TEST(test_service_decided_with_dhcp);
  RUN_TEST(test_service_decided_without_dhcp);
  RUN_TEST(test_service_decided_at_once_otherwise);
  RUN_TEST(test_restart_on_save);
  RUN_TEST(test_eth_link_state);
  RUN_TEST(test_net_mode);
  RUN_TEST(test_eth_retry);
  RUN_TEST(test_ap_only);
  RUN_TEST(test_service_without_ap);
  RUN_TEST(test_ap_only_without_ap);
  RUN_TEST(test_rmii_board_without_radio);
  RUN_TEST(test_eth_log);
  RUN_TEST(test_address_apply);
  RUN_TEST(test_ap_passphrase);
  RUN_TEST(test_ap_hold_keeps_ap_with_uplink_up);
  RUN_TEST(test_ap_hold_off_mode);
  RUN_TEST(test_rekey_password_change_now);
  RUN_TEST(test_rekey_unchanged_none);
  RUN_TEST(test_rekey_ap_off_none);
  RUN_TEST(test_rekey_first_key_deferred);
  return UNITY_END();
}
