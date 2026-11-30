// The settings store of the fixture: the defaults in RAM, nothing saved, so nothing ever changes and no listener is
// called.  Any task: after init() the settings are read-only.

#include "core/config_store.h"

#include <array>

namespace config_store
{

namespace
{

// Written by init() in setup, read-only afterwards.
settings::Settings s_settings;
// Written by add_listener() from setup and the net task start, never called.
std::array<Listener, 4> s_listeners{};

} // namespace

// See config_store.h.
bool init(bool skip_nvs)
{
  (void)skip_nvs;
  return false;
}

// See config_store.h.
bool loaded_from_nvs()
{
  return false;
}

// See config_store.h.
settings::Settings get()
{
  return s_settings;
}

// See config_store.h.
void get_into(settings::Settings &dst)
{
  dst = s_settings;
}

// See config_store.h.
bool factory_network_into(settings::Settings &dst)
{
  settings::copy_network_fields(dst, settings::Settings{});
  return true;
}

// See config_store.h.
bool add_listener(Listener listener)
{
  for (Listener &slot : s_listeners)
  {
    if (slot == nullptr)
    {
      slot = listener;
      return true;
    }
  }
  return false;
}

} // namespace config_store
