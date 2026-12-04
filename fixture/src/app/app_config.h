#pragma once

// Tuning numbers of the fixture product: every cfg:: name the shared code reads (docs/contract.md, "Tuning constants").
// The image is compiled, never run, so the values only have to satisfy the static checks of the shared code; each group
// says what a real product decides there.

#include <cstddef>
#include <cstdint>
#include <sdkconfig.h>
#include <sys/select.h>

#include "bsp/board.h"
#include "mem_health.h"
#include "socket_budget.h"

namespace cfg
{

// One task: name, stack bytes, priority, core (-1 none), stack in PSRAM.
struct TaskSpec
{
  const char *name;
  uint32_t stack_bytes;
  uint8_t priority;
  int8_t core;
  bool psram_stack = false;
};

// Tasks.  A product sizes the stacks by measurement.
constexpr bool kPsramStacks = board::kFeatures.psram;
constexpr uint8_t kTaskLowPriority = 1;
constexpr TaskSpec kTaskNet{"net", 6 * 1024, 3, 0};
constexpr TaskSpec kTaskLog{"logcon", 4 * 1024, 1, 0, kPsramStacks};
constexpr TaskSpec kTaskPortal{"portal", 5 * 1024, 1, 0, false};
// The HTTPS task of the notification channels (src/notify/notify_https_task.cpp): the source's 8 KB, internal stack
// (TLS opens TCP); priority 1, core 0 beside the portal client.
constexpr TaskSpec kTaskNotifyHttps{"notify_https", 8 * 1024, 1, 0, false};
// The flash I/O task (core/flash_io, since 0.63.0): runs the flash calls of PSRAM-stack tasks on a plain ESP32; 3 KB
// internal stack (the ESP-IDF flash driver plus the partition layer), priority above the PSRAM-stack tasks it serves,
// core 0.  Started only where board_model::flash_proxy() holds; the fixture (ESP32-S3) never starts it.
constexpr TaskSpec kTaskFlashIo{"flash_io", 3 * 1024, 4, 0, false};
// Longest wait of a caller for its flash call: one 4 KB sector erase takes up to about 400 ms on the flash chips in
// use, with the queue and a busy task 2 s; below kWdtTimeoutMs (compile check in core/flash_io.cpp).
constexpr uint32_t kFlashIoTimeoutMs = 2000;
constexpr uint32_t kHttpdStackBytes = 8 * 1024;
constexpr uint32_t kLoopTaskStackBytes = 8 * 1024;
constexpr bool kHttpdStackInPsram = false;
constexpr int8_t kHttpdCore = 0;
constexpr uint8_t kHttpdPriority = 5;

// Watchdog and restart.
constexpr uint32_t kWdtSetupTimeoutMs = 60000;
constexpr uint32_t kWdtTimeoutMs = 10000;
constexpr int32_t kTaskAliveMs = 5000;
constexpr uint32_t kRestartLogDrainMs = 100;
constexpr uint32_t kRestartDelayAfterResponseMs = 1000;

// RTC diagnostics header: a value of this product only (docs/contract.md, "RTC magic").
constexpr uint32_t kRtcDiagMagic = 0x46495854;

// Crash-loop escalation.
constexpr uint32_t kSafeModeCrashThreshold = 4;
constexpr uint8_t kCrashPartThreshold = 2;
constexpr uint8_t kCrashWebOffThreshold = 4;
constexpr uint8_t kSwRestartRescueThreshold = 6;
constexpr uint32_t kCrashRescueThreshold = 8;
constexpr uint32_t kCrashStreakResetAfterMs = 10u * 60u * 1000u;

// New firmware confirmation.
constexpr uint32_t kOtaValidateAfterMs = 60u * 1000u;
constexpr uint32_t kOtaWebProbeMs = 5000;
constexpr uint32_t kOtaWebAliveMs = 3 * kOtaWebProbeMs;
constexpr uint32_t kOtaValidateDeadlineMs = 5u * 60u * 1000u;

// Memory checks.
constexpr uint32_t kStackMinFreeBytes = 512;
inline constexpr mem_health::Thresholds kMemThresholds{40000, 16000, kStackMinFreeBytes};
constexpr uint32_t kHeapLowRestartMs = 5u * 60u * 1000u;
constexpr uint32_t kHeapCheckPeriodMs = 5000;
constexpr uint32_t kHeapBlockCheckPeriodMs = 5000;
constexpr uint32_t kMemReportWaitMs = 200;
constexpr size_t kMallocExtmemThreshold = board::kFeatures.psram ? 1024u : 0u;
constexpr size_t kMemRegistryEntries = 32;
constexpr size_t kMemRegistryBlocks = 64;
constexpr uint32_t kMemRegistryLockWaitMs = 10;
constexpr size_t kHeapPageBlocks = 128;

// File system.
constexpr uint32_t kFsUsageMaxAgeMs = 30000;
constexpr uint32_t kFsUsageLockWaitMs = 10;
constexpr uint8_t kFsMaxOpenFiles = 10;
constexpr const char *kFsDirs[] = {"/data"};
constexpr const char *kBootMarkNvsNamespace = "fixture_boot";
constexpr const char *kBootMarkFsPath = "/boot.mark";
constexpr std::size_t kFsFdDumpBytes = 3072;

// Log.
constexpr size_t kLogSlots = 64;
constexpr size_t kLogTextMax = 200;
constexpr uint32_t kLogLockWaitMs = 20;
constexpr uint32_t kIdfLogMinFreeStack = 2560;
constexpr size_t kLogApiMaxEntries = 100;
constexpr size_t kLogUsbRxBuffer = 128;
constexpr size_t kLogUsbTxBuffer = 1024;
constexpr uint32_t kLogUsbRoomWaitMs = 10;
constexpr uint32_t kLogUsbFlushWaitMs = 100;

// Web server idle timing of a screen copy; the fixture has no screen.
constexpr uint32_t kScreenSnapshotIdleFreeMs = 60000;

// Network.
constexpr uint32_t kNetTaskPeriodMs = 250;
constexpr uint32_t kWifiApFallbackMs = 5u * 60u * 1000u;
constexpr uint32_t kWifiRetryPeriodMs = 60000;
constexpr uint32_t kApShutdownGraceMs = 60000;
constexpr uint32_t kNetAutoEthWaitMs = 5000;
constexpr uint32_t kServiceModeEthWaitMs = 60000;
constexpr uint8_t kEthStartAttempts = 3;
constexpr uint32_t kEthStartRetryMs = 5000;
constexpr uint32_t kEthDhcpWaitLogMs = 60000;
constexpr uint8_t kEthPhyLossCount = 3;
constexpr uint32_t kEthPhyLossWindowMs = 60000;
constexpr size_t kWifiScanMaxNetworks = 20;
constexpr uint32_t kWifiScanMsPerChannel = 120;
constexpr uint32_t kWifiScanMinIntervalMs = 10000;
// Wi-Fi scan times (settings page scan, reconnect and roam scans; since 0.9.8): the shortest active dwell per channel
// and the time back on the home channel between two channels (ESP-IDF allows 30-150 ms).  100 and 30 are the values of
// 0.9.7 and before (Arduino's scan default and ESP-IDF's default).  A product lowers the dwell and raises the home time
// when its access points drop a station during a scan.
constexpr uint32_t kWifiScanActiveMinMs = 100;
constexpr uint8_t kWifiScanHomeDwellMs = 30;
// Reconnect by scan (since 0.9.8): false keeps Arduino's automatic reconnect and the retry every kWifiRetryPeriodMs.
// True: every lost or failed connection is tried again through a scan of every channel and the strongest access point
// of the network; the first scan at once, after failures kWifiReconnectBackoffMs doubled up to kWifiRetryPeriodMs; an
// attempt without a connection after kWifiConnectTimeoutMs has failed.
constexpr bool kWifiReconnectByScan = false;
constexpr uint32_t kWifiReconnectBackoffMs = 5000;
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
// Roaming among the access points of the network (since 0.9.8; needs kWifiReconnectByScan): RSSI below the threshold
// for the hold time starts a scan, at most one per minimum interval; a move needs a candidate stronger by the margin.
constexpr bool kWifiRoamEnabled = false;
constexpr int8_t kWifiRoamThresholdDbm = -70;
constexpr uint32_t kWifiRoamHoldMs = 30000;
constexpr uint8_t kWifiRoamMarginDb = 8;
constexpr uint32_t kWifiRoamMinIntervalMs = 5u * 60u * 1000u;
// Periodic roam scan (since 0.18.0): also scan this long after the link came up or the last roam scan, whatever the
// signal, for a much stronger access point of the network; 0 off. Not below kWifiRoamMinIntervalMs (compile check).
constexpr uint32_t kWifiRoamPeriodicMs = 0;
// Restart after a station link loss this long (since 0.18.0), only after the link was up once since boot; a client on
// the configuration AP postpones it; 0 off. Not below kWifiRetryPeriodMs (compile check).
constexpr uint32_t kWifiLinkLossRestartMs = 0;
constexpr const char *kApSsidPrefix = "Fixture-";
constexpr uint8_t kApChannel = 6;
// Channel survey before an AP start (since 0.29.0, contract section 25): false = the AP always starts on kApChannel,
// the behaviour of 0.28.0.
constexpr bool kApChannelSurvey = false;
// AP map entries (since 0.32.0, contract section 27): 0 = no map, the network list of the configuration AP scans as in
// 0.31.0.
constexpr uint8_t kApMapSize = 0;
// AP statistics line period while a client is on the configuration AP (since 0.32.0): 0 = off; the driver dump after
// it: off.
constexpr uint32_t kApStatsPeriodMs = 0;
constexpr bool kApStatsDump = false;
constexpr uint32_t kNetShutdownWaitMs = 1500;

// CPU load sampler (core/cpu_load, since 0.9.9): sample period, view window (sampling stops this long after the last
// status request), task table capacity and the two waits for the result lock.  The values of the product the sampler
// came from: 2 s keeps one sample's kernel lock (about 2 ms) rare, 10 s covers a 2 s page refresh with margin, 32 tasks
// hold the about 20 tasks of a product with room, the publish wait stays short in the shared esp_timer task.
constexpr uint32_t kCpuLoadPeriodMs = 2000;
constexpr uint32_t kCpuLoadViewWindowMs = 10000;
constexpr uint32_t kCpuLoadMaxTasks = 32;
constexpr uint32_t kCpuLoadPublishWaitMs = 2;
constexpr uint32_t kCpuLoadSnapshotWaitMs = 50;

// startupPortal registration.
constexpr uint32_t kPortalRegisterTimeoutMs = 3000;
constexpr uint32_t kPortalPingTimeoutMs = 1500;
constexpr uint32_t kPortalDnsTimeoutMs = 2000;
constexpr uint32_t kPortalDnsPollMs = 50;
constexpr uint32_t kPortalMdnsTimeoutMs = 1500;
constexpr size_t kPortalBodyBytes = 512;
constexpr size_t kPortalAnswerBytes = 1536;
constexpr size_t kPortalPingAnswerBytes = 256;
constexpr uint32_t kPortalWorkerWaitMs = 1000;
constexpr uint8_t kPortalSockets = 1;

// Fault notifier (docs/contract.md §31; the fixture has no owner task, the values are the source's).
constexpr uint32_t kNotifyTickMs = 15000;
constexpr uint32_t kNotifyTestWaitMs = 1000;
constexpr uint32_t kNotifyLockWaitMs = 20;
// The HTTPS task: the longest wait of one client call (the select of the TCP connect, a write's readiness wait) 3 s,
// a connect of a working link takes well under 1 s; connect and handshake end after 10 s, as undici's connect timeout
// under Node's fetch (source values).
constexpr uint32_t kNotifyHttpsStepMs = 3000;
constexpr uint32_t kNotifyHttpsConnectMs = 10000;
constexpr uint8_t kNotifyHttpsSockets = 1; // one HTTPS request at a time

// Web server.
constexpr uint16_t kHttpPort = 80;
// 16 routes (with the 2 of the Wi-Fi setup wizard, 0.31.0), 5 of the notifier (0.43.0) + kHttpUriSpare.
constexpr uint16_t kHttpMaxUriHandlers = 23;
constexpr uint16_t kHttpUriSpare = 2;
// Browser lifetime in seconds of a page file asked for with the current ?v= (asset_cache); 0 = every file revalidates.
// 0 here: the fixture has no measured reload to shorten.
constexpr uint32_t kAssetMaxAgeS = 0;
constexpr uint16_t kHttpMaxOpenSockets = 4;
constexpr uint8_t kHttpClientsDuringTftp = 4;
constexpr uint32_t kHttpTrimRetryMs = 1000;
constexpr uint8_t kHttpFixedSockets = 2;
constexpr uint16_t kHttpIdleMinPermille = 100;
constexpr uint32_t kHttpPaceWindowMs = 50;
constexpr uint32_t kHttpPaceMaxPauseMs = 100;
constexpr uint32_t kStatusCacheMs = 250;
constexpr std::size_t kHttpChunkBytes = 2048;
constexpr uint16_t kHttpRecvTimeoutS = 5;
constexpr uint32_t kHttpSessionIdleLimitMs = 60000;
constexpr uint32_t kHttpSessionBusyLimitMs = 600000;
constexpr uint16_t kHttpSendTimeoutS = 5;
constexpr size_t kHttpMaxJsonBody = 4096;
constexpr uint32_t kHttpBodyRecvRetries = 3;
constexpr uint32_t kHttpBodyDeadlineBaseMs = 10000;
constexpr uint32_t kHttpBodyMinBytesPerS = 1024;
constexpr size_t kHttpStreamChunkBytes = 256;
constexpr size_t kOtaChunkBytes = 4096;

// Sockets: the fixture has the web server, the portal client and the notifier's HTTPS client; the two reserve figures
// the portal client reads stay in the plan at zero.
constexpr unsigned kLwipMaxSockets = CONFIG_LWIP_MAX_SOCKETS;
constexpr socket_budget::Plan kSocketPlan{kHttpFixedSockets,
                                          static_cast<uint8_t>(kHttpMaxOpenSockets),
                                          kHttpClientsDuringTftp,
                                          0,
                                          0,
                                          0,
                                          0,
                                          0,
                                          kNotifyHttpsSockets, // product_tcp: the notifier's HTTPS client
                                          0,
                                          kPortalSockets};
static_assert(socket_budget::fits(kSocketPlan, kLwipMaxSockets), "lwIP socket budget exceeded");

} // namespace cfg
