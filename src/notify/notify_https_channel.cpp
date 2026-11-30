// The HTTPS channel hook of the owner task and the connection check route (notify_internal.h, docs/contract.md §31):
// the hook over the HTTPS task's port (notify_https_task.cpp) follows the stored channel settings before each step,
// its retry notes are logged once, and a check request of httpd is handed to it and its result back. Compiled only
// with notify/notify_https_product.h.
//
// Threads: https_hook(), https_before_step() and https_after_pump() in the owner task (the hook is its own);
// https_check() in httpd; the check slot under s_check_lock (moves only).

#if __has_include("notify/notify_product.h") && __has_include("notify/notify_https_product.h")

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <optional>
#include <string>
#include <string_view>

#include "app/app_config.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "https_api.h"
#include "https_hook.h"
#include "https_transport.h"
#include "notify/notify_internal.h"

namespace notify
{

namespace
{

constexpr const char *kTag = "notify_https";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kNotifyLockWaitMs);
// The check route waits for the check's limit and two owner passes (the start and the hand-over).
constexpr uint32_t kCheckWaitMs = https::kCheckTimeoutMs + 2u * kConfig.owner_pass_ms;

// The check hand-over: httpd writes `body` and raises `asked`; the owner starts it and writes `result` and `answered`;
// under s_check_lock.
struct CheckSlot
{
  uint32_t asked = 0;
  uint32_t started = 0;
  uint32_t answered = 0;
  https::CheckBody body;
  https::CheckResult result;
};

StaticSemaphore_t s_check_lock_buf;
SemaphoreHandle_t s_check_lock = nullptr; // created by https_init_check() before any task runs
CheckSlot s_check;                      // guarded by s_check_lock
std::atomic<bool> s_owner_ran{ false }; // the owner task ran its first HTTPS pass; httpd reads
https::HttpsHook s_hook{ kConfig, internal::https_port() }; // owner task only

// The check fields of a validated check body (the body outlives them).
https::CheckFields check_fields(const https::CheckBody &body)
{
  https::CheckFields fields;
  fields.szybkisms_token = body.szybkisms_token;
  fields.szybkisms_sandbox = body.szybkisms_sandbox;
  fields.pushover_token = body.pushover_token;
  fields.pushover_user = body.pushover_user;
  return fields;
}

} // namespace

namespace internal
{

// See notify_internal.h.
void https_init_check()
{
  s_check_lock = xSemaphoreCreateMutexStatic(&s_check_lock_buf);
}

// See notify_internal.h.
ChannelHook *https_hook()
{
  return &s_hook;
}

// See notify_internal.h.
void https_before_step(std::string_view name, int64_t mono_ms)
{
  https::ChannelSettings channel;
  if (https_channel(channel))
  {
    s_hook.follow(channel, name);
  }
  s_owner_ran.store(true);
  const rtos::MutexLock lock(s_check_lock, 0);
  if (lock.locked() && s_check.started != s_check.asked)
  {
    s_check.started = s_check.asked;
    s_hook.start_check(s_check.body.channel, check_fields(s_check.body), mono_ms);
  }
}

// See notify_internal.h.
void https_after_pump()
{
  if (const std::optional<Transport::RetryNote> retry = s_hook.take_retry(); retry.has_value())
  {
    LOGW(kTag, "message %s over %s: %s, retried (%s)", retry->ref.c_str(), s_hook.name(), outcome_name(retry->outcome),
         retry->detail.c_str());
  }
  std::optional<https::CheckResult> result = s_hook.take_check();
  if (!result.has_value())
  {
    return;
  }
  const rtos::MutexLock lock(s_check_lock, kLockWait);
  if (lock.locked())
  {
    s_check.result = std::move(*result);
    s_check.answered = s_check.started;
  }
}

// See notify_internal.h.
HttpsCheck https_check(JsonObjectConst body)
{
  HttpsCheck answer;
  if (!s_owner_ran.load())
  {
    answer.reply = https::check_reply(https::CheckReply::NoService);
    return answer;
  }
  https::ChannelSettings stored;
  if (!https_channel(stored))
  {
    answer.reply = { 503, kBusyText, nullptr };
    return answer;
  }
  const https::CheckBody checked = https::check_body(body, stored, kChannelKeys);
  if (!checked.field.empty())
  {
    answer.field = checked.field;
    answer.reply = { 400, https::refusal_text(answer.field, checked.unknown, kChannelKeys), nullptr };
    return answer;
  }
  supervisor::WdtRequestGuard wdt("http_notify_check");
  uint32_t id = 0;
  {
    const rtos::MutexLock lock(s_check_lock, kLockWait);
    if (!lock.locked())
    {
      answer.detail = https::timeout_detail(https::kCheckTimeoutMs);
      return answer;
    }
    s_check.body = checked;
    id = ++s_check.asked;
  }
  for (uint32_t waited = 0; waited <= kCheckWaitMs; waited += kConfig.owner_pass_ms)
  {
    wdt.feed();
    vTaskDelay(pdMS_TO_TICKS(kConfig.owner_pass_ms));
    const rtos::MutexLock lock(s_check_lock, kLockWait);
    if (lock.locked() && s_check.answered == id)
    {
      answer.ok = s_check.result.ok;
      answer.detail = s_check.result.detail;
      return answer;
    }
  }
  answer.detail = https::timeout_detail(https::kCheckTimeoutMs);
  return answer;
}

} // namespace internal

} // namespace notify

#endif
