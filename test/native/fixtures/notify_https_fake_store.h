#pragma once

// Test helper: a fake of the NVS keys that hold the protected values of the HTTPS channels on the device
// (src/notify/notify_https_store.cpp): a value is stored by its index, an empty one removes the key, as
// write_protected() does with nvs_erase_key, and a fresh read hands back only the keys stored, as read_protected()
// does.

#include <map>
#include <string>

#include "https_settings.h"

namespace test_support
{

// The fake store; it outlives the settings it holds, as NVS outlives a restart.
class FakeProtectedStore
{
public:
  // Stores every present value of `values`, an empty one removing its key; an absent one leaves its key.
  void save(const notify::https::ProtectedValues &values)
  {
    for (std::size_t index = 0; index < values.size(); ++index)
    {
      if (!values[index].has_value())
      {
        continue;
      }
      if (values[index]->empty())
      {
        keys_.erase(index);
      }
      else
      {
        keys_[index] = *values[index];
      }
    }
  }

  // The values a start reads: one element per stored key, the others empty.
  notify::https::ProtectedValues load() const
  {
    notify::https::ProtectedValues values;
    for (const auto &[index, value] : keys_)
    {
      values[index] = value;
    }
    return values;
  }

  // Count of stored keys.
  std::size_t size() const
  {
    return keys_.size();
  }

private:
  std::map<std::size_t, std::string> keys_;
};

} // namespace test_support
