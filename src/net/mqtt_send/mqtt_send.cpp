// Direct MQTT sender (mqtt_send.h): the queue under one mutex, the task that empties it through
// esp_mqtt_client_publish. The client handle is read and the in-progress mark set under the mutex, so bind(nullptr)
// knows when no publish uses the client any more.

#include "net/mqtt_send/mqtt_send.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstring>

#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/task_start.h"
#include "mqtt_queue.h"

namespace mqtt_send
{

namespace
{

constexpr const char *kTag = "mqtt_send";
// Longest topic and payload one publish copies out of the queue: the product's MQTT limits are below them.
constexpr std::size_t kTopicCap = 256;
constexpr std::size_t kPayloadCap = 4096;
// Lock wait of every caller: post() and the readers never block a watchdog-fed task for longer.
constexpr TickType_t kLockWait = pdMS_TO_TICKS(50);
// Step of bind(nullptr) while a publish runs.
constexpr std::uint32_t kUnbindStepMs = 10;

// Guarded by s_lock: the queue, the client, the connected flag and the in-progress mark.
SemaphoreHandle_t s_lock = nullptr;
StaticSemaphore_t s_lock_buf;
mqtt_queue::Queue s_queue;
esp_mqtt_client_handle_t s_client = nullptr;
bool s_connected = false;
bool s_publishing = false;

// Written once by start() before the task runs, read by the task.
TaskHandle_t s_task = nullptr;
supervisor::Task s_wdt_task{};
supervisor::Stage s_stage{};
char *s_topic = nullptr;   // the message being sent, copied out of the queue (PSRAM)
char *s_payload = nullptr;

// Counters, any task.
std::atomic<std::uint32_t> s_sent{0};
std::atomic<std::uint32_t> s_failed{0};
std::atomic<std::uint32_t> s_dropped{0};

// Takes the oldest message out of the queue into s_topic/s_payload with the client it goes through; false when nothing
// is to be sent. Sets the in-progress mark. Sender task.
bool take_next(esp_mqtt_client_handle_t &client, std::size_t &topic_len, std::size_t &payload_len, bool &retain)
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked() || s_client == nullptr || !s_connected)
  {
    return false;
  }
  const std::optional<mqtt_queue::Message> message = s_queue.front();
  if (!message)
  {
    return false;
  }
  topic_len = message->topic.size() < kTopicCap ? message->topic.size() : kTopicCap - 1;
  payload_len = message->payload.size() < kPayloadCap ? message->payload.size() : kPayloadCap;
  std::memcpy(s_topic, message->topic.data(), topic_len);
  s_topic[topic_len] = '\0';
  std::memcpy(s_payload, message->payload.data(), payload_len);
  retain = message->retain;
  s_queue.pop();
  client = s_client;
  s_publishing = true;
  return true;
}

// Clears the in-progress mark. Every holder keeps the lock only for a copy, so the bounded waits end soon; the task is
// fed between them. Sender task.
void end_publish()
{
  for (;;)
  {
    const rtos::MutexLock lock(s_lock, kLockWait);
    if (lock.locked())
    {
      s_publishing = false;
      return;
    }
    supervisor::feed(s_wdt_task);
  }
}

// The task: waits for a post (or the watchdog period), then writes every waiting message.
void task(void *)
{
  supervisor::register_task(s_wdt_task);
  for (;;)
  {
    supervisor::feed(s_wdt_task);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(cfg::kTaskAliveMs / 2));
    esp_mqtt_client_handle_t client = nullptr;
    std::size_t topic_len = 0;
    std::size_t payload_len = 0;
    bool retain = false;
    while (take_next(client, topic_len, payload_len, retain))
    {
      supervisor::mark(s_wdt_task, s_stage);
      const int id = esp_mqtt_client_publish(client, s_topic, s_payload, static_cast<int>(payload_len), 0,
                                             retain ? 1 : 0);
      end_publish();
      supervisor::mark(s_wdt_task, supervisor::Stage{});
      (id < 0 ? s_failed : s_sent).fetch_add(1, std::memory_order_relaxed);
      supervisor::feed(s_wdt_task);
    }
  }
}

} // namespace

// See mqtt_send.h.
bool start(const cfg::TaskSpec &spec, supervisor::Task task_id, supervisor::Stage stage, std::size_t queue_bytes)
{
  if (s_task != nullptr)
  {
    return true;
  }
  auto *storage = static_cast<std::uint8_t *>(psram::allocate(queue_bytes));
  s_topic = static_cast<char *>(psram::allocate(kTopicCap));
  s_payload = static_cast<char *>(psram::allocate(kPayloadCap));
  if (storage == nullptr || s_topic == nullptr || s_payload == nullptr)
  {
    LOGE(kTag, "no memory for the queue of %u B", static_cast<unsigned>(queue_bytes));
    return false;
  }
  s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
  s_queue.bind({ storage, queue_bytes });
  s_wdt_task = task_id;
  s_stage = stage;
  if (!task_start::start(spec, task, nullptr, &s_task))
  {
    LOGE(kTag, "task not started");
    s_task = nullptr;
    return false;
  }
  return true;
}

// See mqtt_send.h.
bool bind(esp_mqtt_client_handle_t client, std::uint32_t wait_ms)
{
  for (std::uint32_t waited = 0;; waited += kUnbindStepMs)
  {
    {
      const rtos::MutexLock lock(s_lock, kLockWait);
      if (lock.locked() && (client != nullptr || !s_publishing))
      {
        s_client = client;
        s_connected = false;
        s_queue.clear();
        return true;
      }
    }
    if (s_lock == nullptr)
    {
      return true; // never started: nothing can use the client
    }
    if (waited >= wait_ms)
    {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(kUnbindStepMs));
  }
}

// See mqtt_send.h.
void set_connected(bool connected)
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked())
  {
    return;
  }
  s_connected = connected;
  if (!connected)
  {
    s_queue.clear();
  }
}

// See mqtt_send.h.
bool post(std::string_view topic, std::string_view payload, bool retain)
{
  bool queued = false;
  {
    const rtos::MutexLock lock(s_lock, kLockWait);
    queued = lock.locked() && s_client != nullptr && s_connected && topic.size() < kTopicCap &&
             payload.size() <= kPayloadCap && s_queue.push(topic, payload, retain);
  }
  if (!queued)
  {
    s_dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  xTaskNotifyGive(s_task);
  return true;
}

// See mqtt_send.h.
std::size_t pending_bytes()
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  return lock.locked() ? s_queue.bytes() : s_queue.capacity();
}

// See mqtt_send.h.
Counters counters()
{
  return { s_sent.load(std::memory_order_relaxed), s_failed.load(std::memory_order_relaxed),
           s_dropped.load(std::memory_order_relaxed) };
}

} // namespace mqtt_send
