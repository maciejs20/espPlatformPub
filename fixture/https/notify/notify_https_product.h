#pragma once

// The fixture's data of the HTTPS notification channels (docs/contract.md §31, only with kHttpsChannels true): the
// channel keys of the settings JSON and the NVS namespace and keys of the protected values. Product data only.

#include "https_settings.h"

namespace notify
{

inline constexpr https::ChannelKeys kChannelKeys = {
  "notifyChannel",          "notifySzybkismsToken", "notifySzybkismsNumber", "notifySzybkismsType",
  "notifySzybkismsSender",  "notifySzybkismsSandbox", "notifyPushoverToken", "notifyPushoverUser",
  "Clear",                  "Set",                    nullptr
};
// NVS namespace and keys (at most 15 characters each) of the protected values.
inline constexpr const char *kSecretNamespace = "fixture_sec";
inline constexpr const char *kNvsSzybkismsToken = "ntf_sz_tok";
inline constexpr const char *kNvsSzybkismsNumber = "ntf_sz_num";
inline constexpr const char *kNvsPushoverToken = "ntf_po_tok";
inline constexpr const char *kNvsPushoverUser = "ntf_po_user";

} // namespace notify
