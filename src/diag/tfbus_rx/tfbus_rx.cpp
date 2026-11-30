// Receive-only UART of a passive TF-Bus receiver (see tfbus_rx.h).

#include "diag/tfbus_rx/tfbus_rx.h"

#include <esp_timer.h>
#include <freertos/task.h>
#include <hal/uart_ll.h>

#include "tfbus_line.h"

namespace diag::tfbus_rx
{

namespace
{

namespace tfa = ::diag_tfbus_analysis;

// Bytes taken from the driver per read call (owner task stack).
constexpr std::size_t kReadChunk = 256;
// Ticks of the shortest wait for an event while the analysis has a deadline (one tick could end at once).
constexpr TickType_t kMinIdleTicks = 2;

// Time since the product's time base.
uint64_t since(uint64_t t0_us)
{
  const auto now = static_cast<uint64_t>(esp_timer_get_time());
  return now > t0_us ? now - t0_us : 0;
}

// A chunk of bytes into the analysis.
class BytesJob final : public Job
{
public:
  // The chunk `d` of `n` bytes taken at `t_us`; `idle` = the receive time-out ended it.
  BytesJob(const uint8_t *d, std::size_t n, uint64_t t_us, bool idle) : d_(d), n_(n), t_us_(t_us), idle_(idle) {}
  // Hands the chunk over.
  void apply(tfa::Analyzer &a) override { a.bytes(d_, n_, t_us_, idle_); }

private:
  const uint8_t *d_;
  std::size_t n_;
  uint64_t t_us_;
  bool idle_;
};

// A line error into the analysis.
class ErrorJob final : public Job
{
public:
  // Error `kind` at `t_us`.
  ErrorJob(tfa::ErrorKind kind, uint64_t t_us) : kind_(kind), t_us_(t_us) {}
  // Hands the error over.
  void apply(tfa::Analyzer &a) override { a.line_error(kind_, t_us_); }

private:
  tfa::ErrorKind kind_;
  uint64_t t_us_;
};

// The time-out check of the analysis.
class PollJob final : public Job
{
public:
  // The check at `now_us` with the line state `quiet`.
  PollJob(uint64_t now_us, bool quiet) : now_us_(now_us), quiet_(quiet) {}
  // Runs the check.
  void apply(tfa::Analyzer &a) override { a.poll(now_us_, quiet_); }

private:
  uint64_t now_us_;
  bool quiet_;
};

} // namespace

// Hold first, then the driver without a TX ring, then its configuration: only the RX pin, the FIFO threshold and the
// receive time-out of the bus.
esp_err_t Line::open(const Pins &pins, const LineSpec &spec, const char *&step)
{
  port_ = static_cast<uart_port_t>(pins.uart);
  spec_ = spec;
  step = "receive-only pins";
  esp_err_t err = hold_receive(pins);
  if (err != ESP_OK)
  {
    return err;
  }
  step = "uart_driver_install";
  err = uart_driver_install(port_, spec.rx_ring_bytes, 0, spec.events, &events_, 0);
  if (err != ESP_OK)
  {
    events_ = nullptr;
    return err;
  }
  uart_config_t c = {};
  c.baud_rate = static_cast<int>(tfa::kBaud);
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_DISABLE;
  c.stop_bits = UART_STOP_BITS_1;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  step = "uart_param_config";
  err = uart_param_config(port_, &c);
  if (err == ESP_OK)
  {
    step = "uart_set_pin";
    // Only RX: TX, RTS and CTS stay unrouted, so the UART never reaches the transceiver's DI or DE.
    err = uart_set_pin(port_, UART_PIN_NO_CHANGE, pins.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  }
  if (err == ESP_OK)
  {
    step = "uart_set_rx_full_threshold";
    err = uart_set_rx_full_threshold(port_, spec.rx_full_threshold);
  }
  if (err == ESP_OK)
  {
    step = "uart_set_rx_timeout";
    err = uart_set_rx_timeout(port_, tfa::kRxTimeoutChars);
  }
  if (err != ESP_OK)
  {
    (void)uart_driver_delete(port_);
    events_ = nullptr;
    return err;
  }
  open_ = true;
  return ESP_OK;
}

// The driver goes; the event queue with it.
void Line::close()
{
  if (open_)
  {
    (void)uart_driver_delete(port_);
  }
  events_ = nullptr;
  open_ = false;
}

// Bytes and queued events dropped.
void Line::drop_input()
{
  if (!open_)
  {
    return;
  }
  (void)uart_flush_input(port_);
  if (events_ != nullptr)
  {
    xQueueReset(events_);
  }
}

// The driver ring and the hardware FIFO are both empty; a failed read counts as not quiet.
bool Line::quiet() const
{
  std::size_t buffered = 0;
  if (!open_ || uart_get_buffered_data_len(port_, &buffered) != ESP_OK)
  {
    return false;
  }
  return buffered == 0 && uart_ll_get_rxfifo_len(UART_LL_GET_HW(port_)) == 0;
}

// The longest wait, shortened to the analysis deadline.
TickType_t Line::event_wait(const diag_tfbus_analysis::Analyzer &a, uint64_t t0_us) const
{
  const TickType_t longest = pdMS_TO_TICKS(spec_.event_wait_ms);
  const uint64_t deadline = a.deadline_us();
  if (deadline == 0)
  {
    return longest;
  }
  const uint64_t now = since(t0_us);
  const uint64_t ms = deadline > now ? (deadline - now + 999u) / 1000u : 0u;
  if (ms >= spec_.event_wait_ms)
  {
    return longest;
  }
  const TickType_t ticks = pdMS_TO_TICKS(static_cast<uint32_t>(ms));
  return ticks < kMinIdleTicks ? kMinIdleTicks : ticks;
}

// The time stamp is taken when the event leaves the queue; then the time-out check.
void Line::step(const diag_tfbus_analysis::Analyzer &a, Access &access, uint64_t t0_us)
{
  if (!open_ || events_ == nullptr)
  {
    vTaskDelay(pdMS_TO_TICKS(spec_.event_wait_ms));
    return;
  }
  uart_event_t ev{};
  if (xQueueReceive(events_, &ev, event_wait(a, t0_us)) == pdTRUE)
  {
    const uint64_t t_us = since(t0_us);
    if (ev.type == UART_DATA)
    {
      on_data(ev, t_us, access);
    }
    else
    {
      on_error(ev.type, t_us, access);
    }
  }
  poll_due(a, access, t0_us);
}

// The receive time-out flag goes with the last chunk; the earlier chunks of the same event ended the remaining
// characters before it.
void Line::on_data(const uart_event_t &ev, uint64_t t_us, Access &access)
{
  uint8_t buf[kReadChunk];
  std::size_t left = ev.size;
  while (left != 0)
  {
    const int got = uart_read_bytes(port_, buf, left < kReadChunk ? left : kReadChunk, 0);
    if (got <= 0)
    {
      break;
    }
    left -= static_cast<std::size_t>(got);
    const uint64_t back = static_cast<uint64_t>(left) * tfa::kCharNs / 1000u;
    const uint64_t chunk_us = t_us > back ? t_us - back : 0;
    BytesJob job(buf, static_cast<std::size_t>(got), chunk_us, ev.timeout_flag && left == 0);
    access.run(job);
  }
}

// Framing, break, FIFO overflow and ring full are line errors; a parity error cannot occur (no parity) and the other
// events are ignored.
void Line::on_error(uart_event_type_t type, uint64_t t_us, Access &access)
{
  tfa::ErrorKind kind = tfa::ErrorKind::Framing;
  switch (type)
  {
  case UART_FRAME_ERR: kind = tfa::ErrorKind::Framing; break;
  case UART_BREAK: kind = tfa::ErrorKind::Break; break;
  case UART_FIFO_OVF: kind = tfa::ErrorKind::FifoOverflow; break;
  case UART_BUFFER_FULL: kind = tfa::ErrorKind::BufferFull; break;
  default: return;
  }
  ErrorJob job(kind, t_us);
  access.run(job);
  if (type == UART_FIFO_OVF || type == UART_BUFFER_FULL)
  {
    drop_input();
  }
}

// Only once the deadline has passed; the line state decides how far the analysis may close its windows.
void Line::poll_due(const diag_tfbus_analysis::Analyzer &a, Access &access, uint64_t t0_us)
{
  const uint64_t deadline = a.deadline_us();
  const uint64_t now = since(t0_us);
  if (deadline == 0 || now < deadline)
  {
    return;
  }
  PollJob job(now, quiet());
  access.run(job);
}

} // namespace diag::tfbus_rx
