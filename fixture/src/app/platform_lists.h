#pragma once

// The fixture product's whole lists (docs/contract.md, "Lists"): the shortest the shared code accepts.  Macros only.

// X(enumerator, name, priority for the watchdog analysis): supervisor::Task.  App first; Net, Log, Portal required.
#define PLATFORM_TASKS(X)                                                                                              \
  X(App, "app", cfg::kTaskLowPriority)                                                                                 \
  X(Net, "net", cfg::kTaskNet.priority)                                                                                \
  X(Log, "log", cfg::kTaskLog.priority)                                                                                \
  X(Portal, "portal", cfg::kTaskPortal.priority)                                                                       \
  X(NotifyHttps, "notify_https", cfg::kTaskNotifyHttps.priority)                                                      \
  X(FlashIo, "flash_io", cfg::kTaskFlashIo.priority)

// X(enumerator, name): supervisor::Stage.  Idle first; Setup, Wifi, NetPortal, Services required.
#define PLATFORM_STAGES(X)                                                                                             \
  X(Idle, "idle")                                                                                                      \
  X(Setup, "setup")                                                                                                    \
  X(Wifi, "wifi")                                                                                                      \
  X(NetPortal, "net_portal")                                                                                           \
  X(Services, "services")                                                                                              \
  X(NotifyHttps, "notify_https")

// X(enumerator, name, crash_escalation::Restart class): supervisor::RestartReason.  None first; User, Ota, OtaRollback,
// HeapLow, NetUplink required.
#define PLATFORM_RESTART_REASONS(X)                                                                                    \
  X(None, "none", Other)                                                                                               \
  X(User, "user", User)                                                                                                \
  X(Ota, "ota", Ota)                                                                                                   \
  X(HeapLow, "heap_low", HeapLow)                                                                                      \
  X(OtaRollback, "ota_rollback", Ota)                                                                                  \
  X(NetUplink, "net_uplink", Other)                                                                                   \
  X(FlashIo, "flash_io", Other)

// X(enumerator, API id, planned maximum): sockets::Service.  Http, Portal and the two reserve services required.
#define PLATFORM_SOCKET_SERVICES(X)                                                                                    \
  X(Http, "http", static_cast<std::uint8_t>(cfg::kSocketPlan.http_fixed + http_client_limit()))                        \
  X(Portal, "portal", cfg::kPortalSockets)                                                                             \
  X(NotifyHttps, "notify_https", cfg::kNotifyHttpsSockets)

// X(name, stack bytes, built): tasks of the stack list of the memory page.
#define PLATFORM_KNOWN_STACKS(X)                                                                                       \
  X(cfg::kTaskNet.name, cfg::kTaskNet.stack_bytes, true)                                                               \
  X(cfg::kTaskLog.name, cfg::kTaskLog.stack_bytes, true)                                                               \
  X("httpd", cfg::kHttpdStackBytes, true)                                                                              \
  X("loopTask", cfg::kLoopTaskStackBytes, true)                                                                        \
  X(cfg::kTaskPortal.name, cfg::kTaskPortal.stack_bytes, true)                                                         \
  X(cfg::kTaskNotifyHttps.name, cfg::kTaskNotifyHttps.stack_bytes, true)                                              \
  X(cfg::kTaskFlashIo.name, cfg::kTaskFlashIo.stack_bytes,                                       \
    board_model::flash_proxy(board::kSpec.chip, cfg::kPsramStacks))
