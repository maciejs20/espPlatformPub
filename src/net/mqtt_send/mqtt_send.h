#pragma once

// Direct MQTT sender (since 0.25.0, docs/contract.md section 23): a task of its own writes QoS 0 publishes straight to
// the socket with esp_mqtt_client_publish. esp-mqtt sends queued messages (esp_mqtt_client_enqueue) one per turn of its
// loop, and a turn waits up to CONFIG_MQTT_POLL_READ_TIMEOUT_MS (1 s) for broker data, while a QoS 0 message older
// than OUTBOX_EXPIRED_TIMEOUT_MS (30 s) is deleted: a product sending its whole state that way got about 30 messages
// out and lost the rest. Here the messages wait in a byte-bounded queue (lib/net/mqtt_queue, PSRAM) and go out as fast
// as the socket takes them. QoS 1 and the last will stay with the client's own outbox.
//
// The sender opens no connection but writes the socket, so its stack is internal RAM (TaskSpec without psram_stack).
// Threads: start() once from the product's start; bind(), set_connected(), post() and the readers from any task;
// bind(nullptr) waits for a publish in progress, so it is called before the client is stopped or destroyed.

#include <mqtt_client.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "app/app_config.h"
#include "core/supervisor.h"

namespace mqtt_send
{

// Starts the task of `spec` with a queue of `queue_bytes` (PSRAM where the board has it), registered with the watchdog
// as `task` and marking `stage` while it publishes. false (logged) when the memory or the task could not be had; post()
// then refuses everything. Once.
bool start(const cfg::TaskSpec &spec, supervisor::Task task, supervisor::Stage stage, std::size_t queue_bytes);

// Gives the client the queue is sent through (nullptr takes it away). Any change drops the waiting messages, which
// belonged to the old connection. Taking the client away waits at most `wait_ms` for a publish in progress; false when
// it is still running then (the caller must not destroy the client yet and tries again). Any task but the client's
// own event handler.
bool bind(esp_mqtt_client_handle_t client, std::uint32_t wait_ms);

// The client's connection state, from its event handler: while false nothing is sent and the waiting messages are
// dropped (QoS 0 is not kept over a reconnect; the product's state sync after the connect sends them again).
void set_connected(bool connected);

// Queues one QoS 0 message; false when the sender is not running or not connected, or the queue has no room (counted
// in dropped). Any task.
bool post(std::string_view topic, std::string_view payload, bool retain);

// Bytes waiting in the queue (headers included); the product paces its sending by it.
std::size_t pending_bytes();

// Counters since start: messages written, publishes the client refused, messages refused by post().
struct Counters
{
  std::uint32_t sent = 0;
  std::uint32_t failed = 0;
  std::uint32_t dropped = 0;
};
Counters counters();

} // namespace mqtt_send
