#pragma once

// The fixture product's part of the crash-loop escalation: the shortest lists docs/contract.md allows, as macros that
// lib/core/crash_escalation expands by including this header by name.  No code, no state.

// X(enumerator, API name): part of the product a crash is attributed to.  Web, Net, Boot and Unknown are required.
#define CRASH_PARTS_SUBSYSTEMS(X)                                                                                      \
  X(App, "app")                                                                                                        \
  X(Web, "web")                                                                                                        \
  X(Net, "net")                                                                                                        \
  X(Boot, "boot")                                                                                                      \
  X(Unknown, "unknown")

// X(ESP-IDF task name, subsystem).
#define CRASH_PARTS_TASKS(X)                                                                                           \
  X("httpd", Web)                                                                                                      \
  X("net", Net)                                                                                                        \
  X("tiT", Net)                                                                                                        \
  X("sys_evt", Net)                                                                                                    \
  X("wifi", Net)                                                                                                       \
  X("arduino_events", Net)                                                                                             \
  X("portal", Net)

// X(subsystem): what decide() can leave out; at least one entry.
#define CRASH_PARTS_OPTIONAL(X) X(App)

// X(subsystem): what decide() also leaves out at Thresholds::safe_mode crashes in a row; may be empty.
#define CRASH_PARTS_SAFE_MODE(X)

// X(restart class, subsystem): the product's counted fault restarts; may be empty.
#define CRASH_PARTS_FAULT_RESTARTS(X)

// X(URI): the routes the web server keeps in WebMode::Minimal; at least one entry.
#define CRASH_PARTS_MINIMAL_ROUTES(X) X("/health/live") X("/api/logs") X("/api/ota") X("/api/reboot") X("/*")
