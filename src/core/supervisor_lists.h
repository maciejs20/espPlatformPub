#pragma once

// Enums of the supervisor expanded from the product's lists (app/platform_lists.h, Z-927).  Apart from supervisor.h so
// that native tests can read the real numbers without the SDK.  Numbers are stored in RTC memory: see the list header.
// Constants only: any task.

#include <cstdint>

#include "app/platform_lists.h"

namespace supervisor
{

#define SUPERVISOR_LIST_ENUMERATOR(id, ...) id,

// Tasks watched by the supervisor.
enum class Task : uint8_t
{
  PLATFORM_TASKS(SUPERVISOR_LIST_ENUMERATOR) Count
};

// What a task is doing (breadcrumb kept in RTC memory).
enum class Stage : uint8_t
{
  PLATFORM_STAGES(SUPERVISOR_LIST_ENUMERATOR) Count
};

// Restart reasons the generic code owns, after the product's list (X: enumerator, name, crash_escalation::Restart
// class), so no product has to list them.  CrashRetry (since 0.10.5): the retry of parts switched off by the crash
// escalation, class Other so it is never counted as a crash.  WifiLost (since 0.18.0): the station link was down for
// cfg::kWifiLinkLossRestartMs (net/link/wifi_roam.cpp link_loss_step()), class Other.  WifiSetup (since 0.31.0): the
// Wi-Fi setup wizard stored the network (net/wifi_trial.cpp), class User.
#define PLATFORM_OWN_RESTART_REASONS(X)                                                                                \
  X(CrashRetry, "crash_retry", Other) X(WifiLost, "wifi_lost", Other) X(WifiSetup, "wifi_setup", User)

// Why the firmware restarted itself.
enum class RestartReason : uint8_t
{
  PLATFORM_RESTART_REASONS(SUPERVISOR_LIST_ENUMERATOR) PLATFORM_OWN_RESTART_REASONS(SUPERVISOR_LIST_ENUMERATOR) Count
};

#undef SUPERVISOR_LIST_ENUMERATOR

// Required by the generic code: zeroed RTC memory reads as these.
static_assert(static_cast<uint8_t>(Task::App) == 0, "platform_lists.h: the first task is App");
static_assert(static_cast<uint8_t>(Stage::Idle) == 0, "platform_lists.h: the first stage is Idle");
static_assert(static_cast<uint8_t>(RestartReason::None) == 0, "platform_lists.h: the first restart reason is None");
// The app loop marks Services while it starts plugins and product services (contract section 2, since 0.9.29).
static_assert(static_cast<uint8_t>(Stage::Services) < static_cast<uint8_t>(Stage::Count),
              "platform_lists.h: stage Services is required");
// Required by the generic code by name; a list without one of them fails here.
static_assert(static_cast<uint8_t>(RestartReason::User) < static_cast<uint8_t>(RestartReason::Count) &&
                  static_cast<uint8_t>(RestartReason::Ota) < static_cast<uint8_t>(RestartReason::Count) &&
                  static_cast<uint8_t>(RestartReason::OtaRollback) < static_cast<uint8_t>(RestartReason::Count) &&
                  static_cast<uint8_t>(RestartReason::HeapLow) < static_cast<uint8_t>(RestartReason::Count),
              "platform_lists.h: restart reasons User, Ota, OtaRollback and HeapLow are required");

} // namespace supervisor
