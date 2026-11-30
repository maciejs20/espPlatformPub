// Purpose: storage for the supervisor's shared state (task and stage names, RTC diagnostics,
// restart bookkeeping).  Declarations are in core/supervisor/state.h.

#include "core/supervisor/state.h"

namespace supervisor::internal
{

// Name column of a list in app/platform_lists.h.
#define SUPERVISOR_LIST_NAME(id, name, ...) name,

// Names in the order of Task, Stage and RestartReason.
const char *const kTaskNames[kTaskCount] = {PLATFORM_TASKS(SUPERVISOR_LIST_NAME)};
const char *const kStageNames[static_cast<uint8_t>(Stage::Count)] = {PLATFORM_STAGES(SUPERVISOR_LIST_NAME)};
const char *const kRestartNames[static_cast<uint8_t>(RestartReason::Count)] = {
    PLATFORM_RESTART_REASONS(SUPERVISOR_LIST_NAME) PLATFORM_OWN_RESTART_REASONS(SUPERVISOR_LIST_NAME)};

#undef SUPERVISOR_LIST_NAME

RTC_NOINIT_ATTR RtcDiag s_rtc;

esp_reset_reason_t s_reset_reason = ESP_RST_UNKNOWN;
RestartReason s_prev_restart = RestartReason::None;
crash_escalation::Decision s_decision;
char s_culprit[kRtcNameCap] = {};
crash_escalation::Subsystem s_culprit_subsystem = crash_escalation::Subsystem::Count;
std::atomic<uint16_t> s_restarts_refused{0};
std::atomic<uint8_t> s_refused_reason{0};
PrevRun s_prev;
CoreDumpInfo s_core;
char s_reset_text[kResetTextCap] = "unknown";

TaskHandle_t s_task_handles[kMaxTasks] = {};
uint32_t s_setup_done_ms = 0;

std::atomic<uint8_t> s_pending_restart{0};
std::atomic<uint32_t> s_pending_restart_at{0};
std::atomic<bool> s_ota_pending{false};
std::atomic<int8_t> s_http_started{-1};
std::atomic<uint32_t> s_http_alive_ms{0};
std::atomic<uint32_t> s_expected_tasks{0};
uint32_t s_last_heap_check_ms = 0;
std::atomic<uint32_t> s_heap_low_since_ms{0};

} // namespace supervisor::internal
