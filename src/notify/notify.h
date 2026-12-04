#pragma once

// Runtime of the fault notifier (sms-alerts.md, docs/contract.md §31): the settings file (one copy under a lock), the
// service in the product's MQTT owner task (faults from the product, policy steps, delivery through the product's port
// or a direct channel, the state file, the published status body), the open and admin routes' data and the health hook.
// Compiled only when the product supplies notify/notify_product.h; without it nothing here is linked and no call below
// may be made.
//
// Threads: init() and start_https() in the start task before the owner task runs; pass(), on_answer() and https_hook()
// only in the owner task (its stack may write flash); answer_topic(), answer_message(), settings_generation(),
// warning_count(), warnings_json(), stored_json() from any task; save_settings(), replace_settings(), request_test(),
// copy_status(), settings_copy() and add_listener() from httpd.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/psram.h"
#include "core/supervisor.h"
#include "notify_api.h"
#include "notify_service.h"

namespace notify
{

// Starts the HTTPS task of the channels szybkisms.pl and Pushover (cfg::kTaskNotifyHttps, registered as `task` with
// the stage `stage` at the watchdog). Only a product with kHttpsChannels true calls it (elsewhere it is not defined):
// from its start order, once, before the owner task starts. False, logged, when the task did not start (every HTTPS
// message then ends without connection).
bool start_https(supervisor::Task task, supervisor::Stage stage);

// Loads the settings file (a damaged one is kept as `<path>.bad`, an unread one refuses saves until restart). Needs
// the file system mounted. Start task, once, before the owner task starts.
void init();

// One pass of the owner task, every pass with or without a broker: the first pass allocates the service and loads the
// state file; then the test request, a policy step on a fault change, a settings change or every cfg::kNotifyTickMs
// (none before clock_set(), the wait logged once), the delivery through `port` or `hook` (nullptr = MQTT only), the
// state file on change and the published status body. `mqtt_enabled` = the product's MQTT switch, `connected` = the
// broker connection. Owner task only.
void pass(Port &port, ChannelHook *hook, bool mqtt_enabled, bool connected);
// The direct channel the product passes to pass(): the HTTPS channel hook with kHttpsChannels true, else nullptr.
// Owner task only.
ChannelHook *https_hook();
// An MQTT message of the answer topic. Owner task only.
void on_answer(std::string_view payload);
// Writes the answer topic the owner subscribes on every connect before any send; returns its length, 0 (with `out`
// empty) when no answer is awaited, -1 when it does not fit or the settings lock stayed busy. Any task.
int answer_topic(char *out, std::size_t capacity);
// Whether an MQTT message on `topic` is a notifier answer (`.../notify/result`, or the fixed zteBridge answer topic in
// a private build), so the product hands it to on_answer() and not to its own inputs. Constants only, any task (also
// the MQTT client's event handler).
bool answer_message(std::string_view topic);
// Changes with every saved settings change; the owner reconnects when the answer topic changed. Any task.
uint32_t settings_generation();

// Number of notifier warnings now (the product's health hook and navigation badge; never a notification). Any task.
uint32_t warning_count();
// Writes the warnings published by the last pass (`{code, …}` items of the service), none before the first pass or
// while the lock stays busy. Any task.
void warnings_json(JsonArray out);
// Registers a function called after a saved settings change (httpd task, after the copy is replaced); at most
// kListenersMax, false when full.
bool add_listener(void (*listener)());
inline constexpr std::size_t kListenersMax = 4;

// A copy of the settings; false when the lock stayed busy. Any task.
bool settings_copy(Settings &out);
// Merges `request` over the stored settings, validates, writes the file (temp + rename) and takes it. httpd task.
SaveOutcome save_settings(JsonObjectConst request);
// Writes every settings key in stored form into `out`: the settings file members and, with kHttpsChannels true, the
// protected HTTPS values in clear. The result holds secrets: only for the product's backup file, never for an API
// reply or a log (core §7). False when the settings lock stayed busy (or no memory). Any task holding no notifier
// lock.
bool stored_json(JsonObject out);
// Replaces the settings with the whole object `full` (a product backup, e.g. stored_json() of an earlier export): no
// merge over the stored settings, a missing key takes its default; validated, written (file through temp + rename,
// protected values in NVS), taken, settings_generation() bumped and the listeners called like save_settings(), with
// its refusals. A refusal leaves the file, NVS and the copy unchanged. httpd task.
SaveOutcome replace_settings(JsonObjectConst full);

// Result of request_test().
struct TestAnswer
{
  TestReply reply = TestReply::Unavailable;
  std::string id;   // log entry id the page follows
  std::string text; // text of the test message
};
// Hands a test request (to the saved recipient) to the owner task and waits up to cfg::kNotifyTestWaitMs under the
// request watchdog guard; at the limit an unclaimed request is dropped (Unavailable, never sent), a claimed one gets a
// second wait. Unavailable at once while another request has not ended. httpd task.
TestAnswer request_test();

// A copy of the last published status body (settings in front of the service state), for the caller to free; null
// with `length` 0 before the first publish, without memory or while the lock stays busy. httpd task.
psram::Array<char> copy_status(std::size_t &length);

} // namespace notify
