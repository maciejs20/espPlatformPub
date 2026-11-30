// Channel settings of the HTTPS notification channels (notify_internal.h, docs/contract.md §31): the channel keys live
// in the notifier's settings file except the protected four (the szybkisms.pl token and number, the Pushover token
// and user key), which live in the product's NVS namespace kSecretNamespace under its four key names, like the
// secrets of config_store (core §7). A save writes the file, then the changed NVS values, and the old file back when
// they fail (the order of the source's commit_save); the start merges NVS over the file, and a file that still holds
// protected values (a build before the split) has them moved to NVS and is written again without them. No protected
// value is ever logged. Compiled only with notify/notify_https_product.h.

#if __has_include("notify/notify_product.h") && __has_include("notify/notify_https_product.h")

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/platform_util.h>
#include <nvs.h>

#include <array>
#include <atomic>
#include <memory>
#include <new>

#include "app/app_config.h"
#include "core/flash_writes.h"
#include "core/log.h"
#include "core/nvs_handle.h"
#include "core/rtos_lock.h"
#include "https_api.h"
#include "https_settings.h"
#include "notify/notify_internal.h"

namespace notify::internal
{

namespace
{

constexpr const char *kTag = "notify";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kNotifyLockWaitMs);
// The NVS keys of the protected values by https::ProtectedValues index (product data).
constexpr std::array<const char *, https::kProtectedCount> kNvsKeys = { kNvsSzybkismsToken, kNvsSzybkismsNumber,
                                                                         kNvsPushoverToken, kNvsPushoverUser };
// Longest stored value read back: the szybkisms.pl token (the longest protected value) and its NUL.
constexpr std::size_t kNvsValueMax = https::kSzybkismsTokenMax + 1;

StaticSemaphore_t s_lock_buf;
SemaphoreHandle_t s_lock = nullptr;   // guards s_channel
https::ChannelSettings s_channel;     // https_load() and https_take_candidate() (httpd) write; any task copies
https::ChannelSettings s_candidate;   // httpd only
std::atomic<bool> s_file_holds{ false }; // the file still holds protected values (a move that failed at the start)

// Logs a stored channel key that was refused.
void log_refused(const char *key)
{
  LOGW(kTag, "%s: stored %s refused, default in use", kSettingsPath, key);
}

// Wipes every protected value of `values`.
void wipe(https::ProtectedValues &values)
{
  for (std::optional<std::string> &value : values)
  {
    if (value.has_value())
    {
      mbedtls_platform_zeroize(value->data(), value->size());
      value.reset();
    }
  }
}

// Reads the protected values from NVS by index; a missing namespace or key leaves its element empty.
https::ProtectedValues read_protected()
{
  https::ProtectedValues kept;
  core_nvs::Handle handle;
  if (handle.open(kSecretNamespace, core_nvs::Mode::ReadOnly) != ESP_OK)
  {
    return kept;
  }
  std::array<char, kNvsValueMax> buffer{};
  for (std::size_t index = 0; index < kNvsKeys.size(); ++index)
  {
    std::size_t size = buffer.size();
    const esp_err_t err = nvs_get_str(handle.get(), kNvsKeys[index], buffer.data(), &size);
    if (err == ESP_OK)
    {
      kept[index] = std::string(buffer.data());
    }
    else if (err != ESP_ERR_NVS_NOT_FOUND)
    {
      LOGE(kTag, "secret %s: %s", kNvsKeys[index], esp_err_to_name(err));
    }
  }
  mbedtls_platform_zeroize(buffer.data(), buffer.size());
  return kept;
}

// Writes the present values of `values` in one commit, an empty one removed; false, logged, when not stored.
bool write_protected(const https::ProtectedValues &values)
{
  core_nvs::Handle handle;
  esp_err_t err = handle.open(kSecretNamespace, core_nvs::Mode::ReadWrite);
  std::size_t bytes = 0;
  for (std::size_t index = 0; index < kNvsKeys.size() && err == ESP_OK; ++index)
  {
    if (!values[index].has_value())
    {
      continue;
    }
    const std::string &value = *values[index];
    const char *key = kNvsKeys[index];
    err = value.empty() ? nvs_erase_key(handle.get(), key) : nvs_set_str(handle.get(), key, value.c_str());
    err = err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    bytes += value.size();
  }
  if (err == ESP_OK)
  {
    err = nvs_commit(handle.get());
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "channel secrets not stored: %s", esp_err_to_name(err));
    return false;
  }
  flash_writes::note("notify_sec", bytes);
  return true;
}

// A copy of the current channel settings; false when the lock stayed busy.
bool channel_copy(https::ChannelSettings &out)
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  out = s_channel;
  return true;
}

} // namespace

// See notify_internal.h.
void https_load(JsonObject file, bool (*rewrite)())
{
  s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
  const bool in_file = https::holds_protected(file, kChannelKeys);
  https::ProtectedValues kept = read_protected();
  https::merge_protected(file, kept, kChannelKeys);
  wipe(kept);
  https::load_stored(file, kChannelKeys, s_channel, log_refused);
  if (!in_file)
  {
    return;
  }
  https::ProtectedValues values = https::protected_values(s_channel);
  const bool moved = write_protected(values) && rewrite();
  wipe(values);
  s_file_holds.store(!moved);
  if (moved)
  {
    LOGW(kTag, "%s: channel secrets and number moved to NVS", kSettingsPath);
  }
}

// See notify_internal.h. A file that still holds protected values (its move failed at the start) keeps them in its
// old copy, written back on a failed NVS save, so they are not lost.
void https_file_json(JsonObject out, bool candidate)
{
  if (candidate)
  {
    https::file_json(s_candidate, kChannelKeys, out);
    return;
  }
  https::ChannelSettings current;
  if (channel_copy(current))
  {
    if (s_file_holds.load())
    {
      https::to_json(current, kChannelKeys, out);
    }
    else
    {
      https::file_json(current, kChannelKeys, out);
    }
  }
}

// See notify_internal.h.
HttpsPatch https_patch(JsonObjectConst request, bool whole)
{
  https::ChannelSettings current;
  if (!whole && !channel_copy(current))
  {
    return { false, kChannelKeys.channel, kBusyText };
  }
  const https::PatchResult result = whole ? https::replace(request, kChannelKeys, s_candidate)
                                          : https::patch(request, current, kChannelKeys, s_candidate);
  if (result.ok)
  {
    return {};
  }
  return { false, result.field, https::refusal_text(result.field, false, kChannelKeys) };
}

// See notify_internal.h. The copy holds what NVS holds (merged at the start, replaced after every stored save), and
// also a value a failed move at the start kept only in memory.
bool https_stored_json(JsonObject out)
{
  https::ChannelSettings current;
  if (!channel_copy(current))
  {
    return false;
  }
  https::to_json(current, kChannelKeys, out);
  return true;
}

// See notify_internal.h. The values are diffed against NVS itself, so a value held in memory only (a move that failed
// at the start) is written too.
bool https_store_protected()
{
  https::ProtectedValues stored = read_protected();
  https::ProtectedValues values = https::protected_values(s_candidate);
  https::ProtectedValues changed = https::changed_protected(stored, values);
  const bool written = write_protected(changed);
  wipe(stored);
  wipe(values);
  wipe(changed);
  if (written)
  {
    s_file_holds.store(false);
  }
  return written;
}

// See notify_internal.h.
bool https_take_candidate()
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked())
  {
    LOGE(kTag, "lock busy, channel settings take effect at the next start");
    return false;
  }
  s_channel = s_candidate;
  return true;
}

// See notify_internal.h.
void https_page_json(JsonObject page)
{
  https::page_channel_json(kChannelKeys, page);
}

// See notify_internal.h.
void https_public_json(JsonObject settings)
{
  https::ChannelSettings current;
  if (channel_copy(current))
  {
    https::public_json(current, kChannelKeys, settings);
  }
}

// See notify_internal.h.
bool https_key(std::string_view key)
{
  return https::is_key(kChannelKeys, key);
}

// The current channel settings for the owner task and the check route (notify_https_task.cpp); false when busy.
bool https_channel(https::ChannelSettings &out)
{
  return channel_copy(out);
}

} // namespace notify::internal

#endif
