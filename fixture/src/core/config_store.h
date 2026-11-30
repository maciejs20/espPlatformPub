#pragma once

// The settings store the shared code calls (docs/contract.md, "Settings contract"): copies under a lock and listeners
// of changed groups.  The fixture keeps the defaults in RAM; a product stores them.  Any task.

#include <cstdint>

#include "settings_model.h"

namespace config_store
{

// Changed-group bits the shared code tests; a product may add its own.
enum Changed : uint32_t
{
  kChangedNetwork = 1u << 0,
  kChangedIpOnly = 1u << 1,
  kChangedTime = 1u << 2,
  kChangedAuth = 1u << 3,
  kChangedMqtt = 1u << 4,
  kChangedPortal = 1u << 5,
};

// Listener of changed groups: it only sets flags, in the task that saved.
using Listener = void (*)(uint32_t changed);

// Loads the settings; false = defaults.  `skip_nvs`: the crash-loop escalation asks for defaults.
bool init(bool skip_nvs = false);
// True when init() read stored settings.
bool loaded_from_nvs();
// Copy of the current settings.
settings::Settings get();
// Copies the current settings into `dst`, without a temporary on the caller's stack.
void get_into(settings::Settings &dst);
// Replaces the network fields of `dst` with the firmware defaults; false without memory.
bool factory_network_into(settings::Settings &dst);
// Registers a listener; false when the table is full.
bool add_listener(Listener listener);

} // namespace config_store
