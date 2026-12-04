// Settings of the fault notifier (notify.h): one copy under a mutex, the product's kSettingsPath written through a temp
// file and a rename. A stored key refused at the start keeps its default and is logged; a damaged file is kept as
// .bad; an unread one leaves the defaults in use and refuses every save until restart (it would replace the file).
// The zone is not stored here: the runtime fills it from the product's zone rule. With the HTTPS channels the same
// file also holds the channel keys (notify_https_store.cpp keeps them and their protected values in NVS): a save
// writes the file, then the changed NVS values, and the old file back when they fail.

#if __has_include("notify/notify_product.h")

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "notify/notify_internal.h"
#include "notify_transport.h"


namespace notify
{

namespace
{

constexpr const char *kTag = "notify";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kNotifyLockWaitMs);

StaticSemaphore_t s_lock_buf;
SemaphoreHandle_t s_lock = nullptr; // guards s_settings
Settings s_settings;                // init() and save_settings() (httpd) write; any task copies
std::atomic<uint32_t> s_generation{ 1 };
std::atomic<FileState> s_file_state{ FileState::Unread }; // init() writes, save_settings() (httpd) reads
std::array<std::atomic<void (*)()>, kListenersMax> s_listeners{}; // httpd registers and calls

// Logs a stored key that was refused.
void log_refused(const char *key)
{
  LOGW(kTag, "%s: stored %s refused, default in use", kSettingsPath, key);
}

// Writes `settings` to the file, with the HTTPS channel part of the candidate (`candidate`) or of the current channel
// settings; false when not stored.
bool write_settings(const Settings &settings, bool candidate)
{
  JsonDocument doc(psram::json());
  internal::ProductApi::to_json(settings, kKeys, doc.to<JsonObject>());
  if constexpr (internal::kHttpsOn)
  {
    internal::https_file_json(doc.as<JsonObject>(), candidate);
  }
  return internal::write_file(kSettingsPath, doc, "notify_set");
}

// Writes the current settings again (the move of protected values to NVS at the start); false when not stored.
bool rewrite_current()
{
  return write_settings(s_settings, false);
}

// Whether a request key belongs to the HTTPS channel part (a captureless predicate for the notifier patch).
bool channel_key(std::string_view key)
{
  if constexpr (internal::kHttpsOn)
  {
    return internal::https_key(key);
  }
  else
  {
    static_cast<void>(key);
    return false;
  }
}

// The request key equal to `field` (its storage outlives the answer), nullptr when the request has none.
const char *request_key(JsonObjectConst request, const std::string &field)
{
  for (JsonPairConst pair : request)
  {
    if (field == pair.key().c_str())
    {
      return pair.key().c_str();
    }
  }
  return nullptr;
}

// How a save treats the stored settings: a request merged over them, or a whole object over the defaults.
enum class SaveMode : uint8_t
{
  Merge,
  Replace,
};

// The channel part of a save: patched into the candidate; a refusal fills `outcome` (field and its text). True when
// accepted (always without the HTTPS channels).
bool patch_channel(JsonObjectConst request, SaveMode mode, SaveOutcome &outcome)
{
  if constexpr (internal::kHttpsOn)
  {
    const internal::HttpsPatch patched = internal::https_patch(request, mode == SaveMode::Replace);
    if (!patched.ok)
    {
      outcome.patch = { false, request_key(request, patched.field), Field::Unknown };
      outcome.refusal = patched.text;
    }
    return patched.ok;
  }
  else
  {
    static_cast<void>(request);
    static_cast<void>(mode);
    static_cast<void>(outcome);
    return true;
  }
}

// Stores the candidate: the file, then (with the HTTPS channels) the changed protected values in NVS, the old file
// back with `current` when they fail. True when stored.
bool store_candidate(const Settings &candidate, const Settings &current)
{
  if (!write_settings(candidate, true))
  {
    return false;
  }
  if constexpr (internal::kHttpsOn)
  {
    if (!internal::https_store_protected())
    {
      if (!write_settings(current, false))
      {
        LOGE(kTag, "%s and the channel secrets differ until the next save", kSettingsPath);
      }
      return false;
    }
  }
  return true;
}

// Calls every registered listener.
void notify_listeners()
{
  for (std::atomic<void (*)()> &slot : s_listeners)
  {
    if (void (*listener)() = slot.load(); listener != nullptr)
    {
      listener();
    }
  }
}

} // namespace

namespace internal
{

// See notify_internal.h.
void init_settings()
{
  s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
  recover(kSettingsPath);
  JsonDocument doc(psram::json());
  const FileState state = read_file(kSettingsPath, doc);
  s_file_state.store(state);
  if (state == FileState::Unread)
  {
    LOGE(kTag, "%s not read, defaults in use and saves refused", kSettingsPath);
  }
  else if (state == FileState::Damaged)
  {
    keep_bad(kSettingsPath);
  }
  JsonObjectConst stored = state == FileState::Loaded ? doc.as<JsonObjectConst>() : JsonObjectConst();
  ProductApi::load_stored(stored, kKeys, s_settings, log_refused);
  if constexpr (kHttpsOn)
  {
    https_load(state == FileState::Loaded ? doc.as<JsonObject>() : doc.to<JsonObject>(), rewrite_current);
  }
}

} // namespace internal

// See notify.h.
void init()
{
  internal::init_publish();
  internal::init_settings();
}


// See notify.h.
bool settings_copy(Settings &out)
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  out = s_settings;
  return true;
}

// See notify.h.
uint32_t settings_generation()
{
  return s_generation.load();
}

// See notify.h.
bool add_listener(void (*listener)())
{
  for (std::atomic<void (*)()> &slot : s_listeners)
  {
    void (*expected)() = nullptr;
    if (slot.compare_exchange_strong(expected, listener))
    {
      return true;
    }
  }
  return false;
}

// See notify.h.
int answer_topic(char *out, std::size_t capacity)
{
  const std::unique_ptr<Settings> settings(new (std::nothrow) Settings);
  if (capacity == 0 || !settings || !settings_copy(*settings))
  {
    return -1;
  }
  const ContractSpec &spec = contract_spec(settings->contract, internal::kBuildConfig.zte);
  if (!spec.answer_always && !settings->await_answer)
  {
    out[0] = '\0';
    return 0;
  }
  const std::string topic = notify::answer_topic(spec, settings->prefix);
  if (topic.size() + 1 > capacity)
  {
    return -1;
  }
  std::memcpy(out, topic.c_str(), topic.size() + 1);
  return static_cast<int>(topic.size());
}

// See notify.h.
bool answer_message(std::string_view topic)
{
  return is_answer_topic(topic, internal::kBuildConfig.zte);
}

namespace
{

// A save of `request` in `mode`: validated, the file (temp + rename) and the protected NVS values written, the copy
// taken, the generation bumped and the listeners called; a refusal changes nothing. A copy not taken because a lock
// stayed busy is reported as saved and pending (applied at the next start). The candidate and the current
// copy go on the heap, not on the httpd stack. httpd task.
SaveOutcome save(JsonObjectConst request, SaveMode mode)
{
  SaveOutcome outcome;
  if (!save_allowed(s_file_state.load()))
  {
    LOGW(kTag, "settings save refused: %s was not read", kSettingsPath);
    outcome.unread = true;
    return outcome;
  }
  const std::unique_ptr<Settings> current(new (std::nothrow) Settings);
  const std::unique_ptr<Settings> candidate(new (std::nothrow) Settings);
  if (!current || !candidate || !settings_copy(*current))
  {
    outcome.busy = true;
    return outcome;
  }
  outcome.patch = mode == SaveMode::Merge
                      ? internal::ProductApi::patch(request, *current, kKeys, *candidate, channel_key)
                      : internal::ProductApi::replace(request, *current, kKeys, *candidate, channel_key);
  if (!outcome.patch.ok || !patch_channel(request, mode, outcome) || !store_candidate(*candidate, *current))
  {
    return outcome;
  }
  outcome.saved = true;
  if constexpr (internal::kHttpsOn)
  {
    outcome.pending = !internal::https_take_candidate();
  }
  {
    const rtos::MutexLock lock(s_lock, kLockWait);
    if (!lock.locked())
    {
      // Stored: the next start reads the file.
      LOGE(kTag, "lock busy, settings take effect at the next start");
      outcome.pending = true;
      return outcome;
    }
    s_settings = *candidate;
  }
  s_generation.fetch_add(1);
  notify_listeners();
  return outcome;
}

} // namespace

// See notify.h.
SaveOutcome save_settings(JsonObjectConst request)
{
  return save(request, SaveMode::Merge);
}

// See notify.h.
SaveOutcome replace_settings(JsonObjectConst full)
{
  return save(full, SaveMode::Replace);
}

// See notify.h. The settings copy goes on the heap, not on the caller's stack.
bool stored_json(JsonObject out)
{
  const std::unique_ptr<Settings> settings(new (std::nothrow) Settings);
  if (!settings || !settings_copy(*settings))
  {
    return false;
  }
  internal::ProductApi::to_json(*settings, kKeys, out);
  if constexpr (internal::kHttpsOn)
  {
    return internal::https_stored_json(out);
  }
  return true;
}

} // namespace notify

#endif
