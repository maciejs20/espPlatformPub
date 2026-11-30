// Byte-bounded FIFO of MQTT messages (mqtt_queue.h). Not thread-safe.

#include "mqtt_queue.h"

#include <cstring>

namespace mqtt_queue
{

namespace
{

// Reads a 16-bit length stored low byte first.
std::size_t read_length(const std::uint8_t *at)
{
  return static_cast<std::size_t>(at[0]) | (static_cast<std::size_t>(at[1]) << 8);
}

// Stores a 16-bit length low byte first.
void write_length(std::uint8_t *at, std::size_t length)
{
  at[0] = static_cast<std::uint8_t>(length & 0xFF);
  at[1] = static_cast<std::uint8_t>((length >> 8) & 0xFF);
}

} // namespace

// See mqtt_queue.h.
void Queue::bind(std::span<std::uint8_t> storage)
{
  storage_ = storage;
  clear();
}

// See mqtt_queue.h. The free bytes are those before the head and after the tail; the records move to the front only
// when the tail alone has too few.
bool Queue::push(std::string_view topic, std::string_view payload, bool retain)
{
  if (topic.empty() || topic.size() > kMaxPartBytes || payload.size() > kMaxPartBytes)
  {
    return false;
  }
  const std::size_t need = record_bytes(topic, payload);
  if (need > storage_.size() - bytes())
  {
    return false;
  }
  if (need > storage_.size() - tail_)
  {
    std::memmove(storage_.data(), storage_.data() + head_, bytes());
    tail_ -= head_;
    head_ = 0;
  }
  std::uint8_t *at = storage_.data() + tail_;
  write_length(at, topic.size());
  write_length(at + 2, payload.size());
  at[4] = retain ? 1 : 0;
  std::memcpy(at + kHeaderBytes, topic.data(), topic.size());
  if (!payload.empty())
  {
    std::memcpy(at + kHeaderBytes + topic.size(), payload.data(), payload.size());
  }
  tail_ += need;
  ++count_;
  return true;
}

// See mqtt_queue.h.
std::optional<Message> Queue::front() const
{
  if (count_ == 0)
  {
    return std::nullopt;
  }
  const std::uint8_t *at = storage_.data() + head_;
  const std::size_t topic_bytes = read_length(at);
  const std::size_t payload_bytes = read_length(at + 2);
  const char *text = reinterpret_cast<const char *>(at + kHeaderBytes);
  return Message{ std::string_view(text, topic_bytes), std::string_view(text + topic_bytes, payload_bytes),
                  at[4] != 0 };
}

// See mqtt_queue.h.
void Queue::pop()
{
  if (count_ == 0)
  {
    return;
  }
  const std::uint8_t *at = storage_.data() + head_;
  head_ += kHeaderBytes + read_length(at) + read_length(at + 2);
  if (--count_ == 0)
  {
    head_ = tail_ = 0;
  }
}

// See mqtt_queue.h.
void Queue::clear()
{
  head_ = tail_ = count_ = 0;
}

} // namespace mqtt_queue
