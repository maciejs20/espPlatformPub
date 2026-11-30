// Service of the fault notifier in the product's MQTT owner task (notify.h): reads the product's one fault model
// (collect()), runs a policy step on a fault or settings change and every cfg::kNotifyTickMs, delivers through the
// product's port or a direct channel, logs every result once, saves the state file on change and publishes the status
// state and the warnings for httpd and the health hook. No step before the product's clock_set(): the local day, the
// allowed hours and the HH:MM of the text need the time.

#if __has_include("notify/notify_product.h")

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sys/time.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "notify/notify_internal.h"
#include "notify_handoff.h"

namespace notify
{

namespace
{

constexpr const char *kTag = "notify";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kNotifyLockWaitMs);
// The test wait looks for the answer ten times per cfg::kNotifyTestWaitMs.
constexpr uint32_t kTestPollMs = cfg::kNotifyTestWaitMs / 10 > 0 ? cfg::kNotifyTestWaitMs / 10 : 1;

// What the owner task keeps; allocated by the first pass, in that task.
struct Work
{
  internal::ProductService service;
  Settings settings;
  uint32_t generation = 0;
  std::string zone_rule;   // the product's zone rule the settings' zone was parsed from
  std::string signature;   // the fault list of the last step, to see a change
  std::vector<Fault> faults;
  bool settled = true;
  int64_t next_step_ms = 0;
  bool mqtt_enabled = false;
  bool connected = false;
  ChannelHook *hook = nullptr; // the direct channel of this pass (the product's https_hook()), nullptr = MQTT only
  bool dirty = true;          // the published state is out of date
  bool settings_taken = false; // the stored settings were taken once; before it nothing runs
  bool clock_logged = false;
};

// One published text block in PSRAM, swapped under s_publish_lock.
struct Block
{
  char *text = nullptr;
  std::size_t length = 0;
};

std::unique_ptr<Work> s_work; // owner task only
StaticSemaphore_t s_publish_lock_buf;
SemaphoreHandle_t s_publish_lock = nullptr; // guards s_state and s_warnings_text
Block s_state;                              // the service's status_json; owner swaps, httpd copies
Block s_warnings_text;                      // its `warnings` array; owner swaps, any task copies
std::atomic<uint32_t> s_warnings{ 0 };      // owner writes; any task reads
// The test request: httpd asks, the owner claims it, writes the answer and finishes (notify_handoff.h; SRAM atomic).
Handoff s_test;
TestAnswer s_test_answer; // written by the owner between claim and finish, read by httpd after done and before take

// Monotonic milliseconds since start.
int64_t mono_ms()
{
  return esp_timer_get_time() / 1000;
}

// Epoch milliseconds, or 0 while the product's clock is not set.
int64_t wall_ms()
{
  if (!clock_set())
  {
    return 0;
  }
  timeval now{};
  gettimeofday(&now, nullptr);
  return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_usec / 1000;
}

// A PSRAM copy of `text`; null without memory.
char *copy_text(const std::string &text)
{
  auto *block = static_cast<char *>(psram::allocate(text.size() + 1));
  if (block != nullptr)
  {
    std::memcpy(block, text.c_str(), text.size() + 1);
  }
  return block;
}

// Swaps `fresh` into `slot` under the publish lock; the old block is released. False (fresh released) when busy.
bool swap_in(Block &slot, Block fresh)
{
  {
    const rtos::MutexLock lock(s_publish_lock, kLockWait);
    if (lock.locked())
    {
      std::swap(slot, fresh);
    }
    else
    {
      psram::release(fresh.text);
      return false;
    }
  }
  psram::release(fresh.text);
  return true;
}

// Builds and swaps in the published state and warnings; a failed allocation keeps the old ones for the next pass.
void publish(Work &work)
{
  JsonDocument doc(psram::json());
  work.service.status_json(work.settings, work.mqtt_enabled, work.connected, doc.to<JsonObject>(), work.hook);
  s_warnings.store(static_cast<uint32_t>(
      work.service.warning_count(work.settings, work.mqtt_enabled, work.connected, work.hook)));
  std::string state;
  std::string warnings;
  serializeJson(doc, state);
  serializeJson(doc["warnings"], warnings);
  char *state_block = doc.overflowed() ? nullptr : copy_text(state);
  char *warnings_block = state_block == nullptr ? nullptr : copy_text(warnings);
  if (warnings_block == nullptr)
  {
    psram::release(state_block);
    return;
  }
  const bool swapped = swap_in(s_state, { state_block, state.size() });
  work.dirty = !(swap_in(s_warnings_text, { warnings_block, warnings.size() }) && swapped);
}

// Logs what a pump did: a retry or the end of a message, with its channel.
void log_pumped(const PumpResult &pumped)
{
  const char *channel = pumped.channel.empty() ? "mqtt" : pumped.channel.c_str();
  if (pumped.retry.has_value())
  {
    LOGW(kTag, "message %s to %s: %s, retried", pumped.retry->ref.c_str(), pumped.recipient.c_str(),
         outcome_name(pumped.retry->outcome));
  }
  if (!pumped.result.has_value())
  {
    return;
  }
  const SendResult &result = *pumped.result;
  if (result.outcome == Outcome::Sent)
  {
    LOGI(kTag, "message %s sent to %s over %s", result.ref.c_str(), pumped.recipient.c_str(), channel);
    return;
  }
  LOGE(kTag, "message %s to %s over %s not sent: %s %s %s", result.ref.c_str(), pumped.recipient.c_str(), channel,
       outcome_name(result.outcome), result.error.c_str(), result.detail.c_str());
}

// Claims a test request of httpd, carries it out and writes its answer; a request httpd dropped before the claim is
// never carried out.
void take_test(Work &work, int64_t wall)
{
  if (!s_test.claim())
  {
    return;
  }
  TestAnswer answer;
  answer.reply = TestReply::NoClock;
  if (wall != 0)
  {
    const TestOutcome outcome = work.service.send_test(work.settings, wall, work.hook);
    answer.reply = test_reply_of(outcome.refusal);
    answer.id = outcome.id;
    answer.text = outcome.text;
    if (answer.reply == TestReply::Queued)
    {
      internal::save_state(work.service);
      work.dirty = true;
    }
  }
  s_test_answer = answer;
  if (!s_test.finish())
  {
    LOGW(kTag, "test queued, its answer came after httpd gave up waiting");
  }
}

// Takes the zone of the product's rule when it changed (the default zone for a rule that does not parse, logged).
bool take_zone(Work &work)
{
  const char *rule = zone_rule();
  const std::string text = rule == nullptr ? std::string() : std::string(rule);
  if (text == work.zone_rule && work.settings_taken)
  {
    return false;
  }
  work.zone_rule = text;
  Zone zone = default_zone();
  if (!parse_zone(text.c_str(), zone))
  {
    LOGW(kTag, "time zone rule not usable, default zone");
  }
  work.settings.zone = zone;
  return true;
}

// Takes changed settings, keeping the zone; false while unchanged or the lock is busy (retried next pass).
bool take_settings(Work &work)
{
  const uint32_t generation = settings_generation();
  const Zone zone = work.settings.zone;
  if (generation == work.generation || !settings_copy(work.settings))
  {
    return false;
  }
  work.settings.zone = zone;
  work.generation = generation;
  work.settings_taken = true;
  work.dirty = true;
  return true;
}

// The fault list text that changes with any fault, its first-seen time or the settled flag.
std::string signature(const std::vector<Fault> &faults, bool settled)
{
  std::string text = settled ? "1" : "0";
  for (const Fault &fault : faults)
  {
    text += '\n' + fault_key(fault.code, fault.source) + '|' + std::to_string(fault.first_seen_ms);
  }
  return text;
}

// A policy step when due (a fault or settings change, or the tick) once the clock is set; the wait logged once.
void step_when_due(Work &work, int64_t mono, int64_t wall, bool settings_changed)
{
  if (wall == 0)
  {
    if (!work.clock_logged)
    {
      LOGW(kTag, "clock not set: notifications wait for the time");
      work.clock_logged = true;
    }
    return;
  }
  work.clock_logged = false;
  std::vector<Fault> faults;
  bool settled = true;
  collect(faults, settled);
  std::string now = signature(faults, settled);
  if (!settings_changed && mono < work.next_step_ms && now == work.signature)
  {
    return;
  }
  work.signature.swap(now);
  work.faults.swap(faults);
  work.settled = settled;
  work.next_step_ms = mono + cfg::kNotifyTickMs;
  if (work.service.step(work.faults, work.settings, wall, mono, work.mqtt_enabled && work.connected, work.settled,
                        work.hook))
  {
    internal::save_state(work.service);
  }
  work.dirty = true;
}

// The first pass: the work block and the stored state.
bool start_work()
{
  s_work.reset(new (std::nothrow) Work);
  if (!s_work)
  {
    LOGE(kTag, "no memory for the notifier, retried");
    return false;
  }
  internal::load_state(s_work->service);
  // Messages in flight at the last save were refunded: stored at once, so a crash does not refund them twice.
  if (s_work->service.settled_on_load())
  {
    internal::save_state(s_work->service);
  }
  return true;
}

// The head of the status body, `{"page":{…},"settings":{…},`: the page facts of the product and the notifier keys and,
// with the HTTPS channels, the channel key names in the page and the public channel keys (protected values only as
// `<key>Set`).
std::string settings_head(const Settings &settings)
{
  constexpr PageFacts kFacts = page_facts(internal::kBuildConfig, kKeys, kRoutes, internal::kHttpsOn);
  if constexpr (!internal::kHttpsOn)
  {
    return status_head(settings, kFacts);
  }
  else
  {
    JsonDocument page(psram::json());
    JsonObject page_object = page.to<JsonObject>();
    page_json(kFacts, page_object);
    internal::https_page_json(page_object);
    JsonDocument doc(psram::json());
    JsonObject object = doc.to<JsonObject>();
    internal::ProductApi::to_json(settings, kKeys, object);
    internal::https_public_json(object);
    return head_text(page.as<JsonObjectConst>(), doc.as<JsonObjectConst>());
  }
}

// Copies a published block into a fresh PSRAM block; null when none, busy or no memory.
psram::Array<char> copy_block(const Block &slot, std::size_t &length)
{
  length = 0;
  const rtos::MutexLock lock(s_publish_lock, kLockWait);
  if (!lock.locked() || slot.text == nullptr)
  {
    return nullptr;
  }
  psram::Array<char> copy(static_cast<char *>(psram::allocate(slot.length + 1)));
  if (copy != nullptr)
  {
    std::memcpy(copy.get(), slot.text, slot.length + 1);
    length = slot.length;
  }
  return copy;
}

} // namespace

namespace internal
{

// See notify_internal.h.
void init_publish()
{
  s_publish_lock = xSemaphoreCreateMutexStatic(&s_publish_lock_buf);
}

} // namespace internal

// See notify.h.
void pass(Port &port, ChannelHook *hook, bool mqtt_enabled, bool connected)
{
  if (!s_work && !start_work())
  {
    return;
  }
  Work &work = *s_work;
  const int64_t mono = mono_ms();
  const int64_t wall = wall_ms();
  if (hook != work.hook)
  {
    work.hook = hook;
    work.dirty = true;
  }
  const bool zone_changed = take_zone(work);
  const bool settings_changed = take_settings(work) || zone_changed;
  if (mqtt_enabled != work.mqtt_enabled || connected != work.connected)
  {
    work.mqtt_enabled = mqtt_enabled;
    work.connected = connected;
    work.dirty = true;
  }
  if constexpr (internal::kHttpsOn)
  {
    internal::https_before_step(work.settings.name, mono);
  }
  if (work.settings_taken)
  {
    take_test(work, wall);
    step_when_due(work, mono, wall, settings_changed);
  }
  const PumpResult pumped = work.service.pump(mono, wall, connected, work.settings.prefix, port, hook);
  log_pumped(pumped);
  if constexpr (internal::kHttpsOn)
  {
    internal::https_after_pump();
  }
  if (pumped.save)
  {
    internal::save_state(work.service);
    work.dirty = true;
  }
  if (work.dirty)
  {
    publish(work);
  }
}

// See notify.h.
ChannelHook *https_hook()
{
  if constexpr (internal::kHttpsOn)
  {
    return internal::https_hook();
  }
  else
  {
    return nullptr;
  }
}

// See notify.h.
void on_answer(std::string_view payload)
{
  if (s_work)
  {
    s_work->service.on_answer(payload, wall_ms());
  }
}

// See notify.h.
uint32_t warning_count()
{
  return s_warnings.load();
}

// See notify.h.
void warnings_json(JsonArray out)
{
  std::size_t length = 0;
  const psram::Array<char> copy = copy_block(s_warnings_text, length);
  if (copy == nullptr)
  {
    return;
  }
  JsonDocument doc(psram::json());
  if (!deserializeJson(doc, copy.get(), length) && doc.is<JsonArray>())
  {
    for (JsonVariantConst item : doc.as<JsonArrayConst>())
    {
      out.add(item);
    }
  }
}

// See notify.h. The stored settings are read now (a save shows at once, before the next pass), the state is the
// last published one.
psram::Array<char> copy_status(std::size_t &length)
{
  length = 0;
  const std::unique_ptr<Settings> settings(new (std::nothrow) Settings);
  if (!settings || !settings_copy(*settings))
  {
    return nullptr;
  }
  std::size_t state_length = 0;
  const psram::Array<char> state = copy_block(s_state, state_length);
  if (state == nullptr)
  {
    return nullptr;
  }
  const std::string head = settings_head(*settings);
  const std::string_view state_text(state.get(), state_length);
  const std::size_t capacity = status_length(head, state_text);
  psram::Array<char> body(static_cast<char *>(psram::allocate(capacity + 1)));
  length = body == nullptr ? 0 : compose_status(head, state_text, body.get(), capacity);
  if (length == 0)
  {
    return nullptr;
  }
  return body;
}

namespace
{

// Waits up to cfg::kNotifyTestWaitMs for the answer of the test request, fed; true when it is written.
bool wait_test(supervisor::WdtRequestGuard &wdt)
{
  for (uint32_t waited = 0; waited <= cfg::kNotifyTestWaitMs; waited += kTestPollMs)
  {
    if (s_test.done())
    {
      return true;
    }
    wdt.feed();
    vTaskDelay(pdMS_TO_TICKS(kTestPollMs));
  }
  return s_test.done();
}

} // namespace

// See notify.h. A request the owner claimed is carried out, so httpd waits for its answer once more before it gives
// up; only an unclaimed request is dropped at the limit.
TestAnswer request_test()
{
  TestAnswer answer;
  if (!s_test.ask())
  {
    return answer;
  }
  supervisor::WdtRequestGuard wdt("http_notify_test");
  if (!wait_test(wdt))
  {
    if (s_test.drop())
    {
      return answer; // never claimed: never carried out
    }
    // Claimed: the owner queues the message now (an in-memory step), so its answer follows shortly.
    if (!wait_test(wdt) && s_test.abandon())
    {
      return answer; // the owner logs the late answer when it finishes
    }
  }
  answer = s_test_answer;
  s_test.take();
  return answer;
}

} // namespace notify

#endif
