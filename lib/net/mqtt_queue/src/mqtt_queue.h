#pragma once

// Byte-bounded FIFO of MQTT messages for the direct sender (src/net/mqtt_send, since 0.25.0): each record is a small
// header, the topic and the payload, packed one after another in storage the owner gives (PSRAM on the device). The
// space of the oldest records is reused by moving the rest to the front when the tail has no room, so a message that
// fits the free bytes is always taken. Not thread-safe: the owner holds its lock around every call.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace mqtt_queue
{

// Bytes of a record before its topic: topic length, payload length (16 bits each), retain flag.
inline constexpr std::size_t kHeaderBytes = 5;
// Longest topic and payload one record holds (the 16-bit lengths).
inline constexpr std::size_t kMaxPartBytes = 0xFFFF;

// One queued message; the views point into the storage and stay valid until the next push, pop or clear.
struct Message
{
  std::string_view topic;
  std::string_view payload;
  bool retain = false;
};

// The queue.
class Queue
{
public:
  // Takes the storage and empties the queue; an empty span takes nothing.
  void bind(std::span<std::uint8_t> storage);
  // Appends a message; false (nothing changed) when the queue has no storage, the topic is empty, a part is longer
  // than kMaxPartBytes or the free bytes are too few.
  bool push(std::string_view topic, std::string_view payload, bool retain);
  // The oldest message, none while empty.
  std::optional<Message> front() const;
  // Drops the oldest message; nothing while empty.
  void pop();
  // Drops every message.
  void clear();
  // Bytes in use (headers included) and messages waiting.
  std::size_t bytes() const { return tail_ - head_; }
  std::size_t count() const { return count_; }
  // Bytes of the storage.
  std::size_t capacity() const { return storage_.size(); }

private:
  std::span<std::uint8_t> storage_;
  std::size_t head_ = 0;
  std::size_t tail_ = 0;
  std::size_t count_ = 0;
};

// Bytes a message takes in the queue.
constexpr std::size_t record_bytes(std::string_view topic, std::string_view payload)
{
  return kHeaderBytes + topic.size() + payload.size();
}

} // namespace mqtt_queue
