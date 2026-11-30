#pragma once

// Receive-only UART of a passive TF-Bus receiver (docs/contract.md section 20): the transceiver held in receive
// (tfbus_hold.h) before the driver exists, the driver installed with an RX ring and an event queue and no TX ring,
// only the RX pin routed (TX, RTS and CTS never), plain UART mode (never RS-485 half duplex), the fixed 115200 8N1 of
// the bus (diag_tfbus_analysis tfbus_line.h).  step() waits for one UART event at most until the analysis' next
// deadline, hands the bytes or the line error to the analysis, then lets it check its time-outs with the line counted
// as quiet only when the RX FIFO and the driver ring are empty.  Nothing here writes to the UART: check_targets.py
// (check_rx_only.py) refuses every write, RTS and mode call, a TX ring and a routed TX pin in this directory.
//
// The analysis, its lock and its observers are the product's: step() reaches the analysis only through the product's
// Access, which runs a Job under the product's lock (and feeds its watchdog while it waits).  Times handed to the
// analysis are µs of esp_timer since the product's time base `t0_us`.
//
// Threads: one owner task (the product's receive task) for every method; no log (the caller logs the failed step).

#include <driver/uart.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

#include "diag/tfbus_rx/tfbus_hold.h"
#include "tfbus_analyzer.h"

namespace diag::tfbus_rx
{

// The product's sizes and waits of the receiver (its config constants; docs/contract.md section 20).
struct LineSpec
{
  int rx_ring_bytes = 0;         // driver RX ring (bytes, above the 128-byte hardware FIFO)
  int events = 0;                // driver event queue length
  uint8_t rx_full_threshold = 0; // FIFO fill (bytes) that wakes the driver before the receive time-out
  uint32_t event_wait_ms = 0;    // longest wait for one event (the task feeds its watchdog between two waits)
};

// One piece of work on the analysis, run by the product under its lock.
class Job
{
public:
  // Does the work on `a`.
  virtual void apply(diag_tfbus_analysis::Analyzer &a) = 0;

protected:
  ~Job() = default;
};

// The product's access to its analysis: runs `job` on it under the product's lock; it returns only after the job ran
// (waiting for the lock in steps and feeding the owner task's watchdog between them).
class Access
{
public:
  // Runs `job` under the lock.
  virtual void run(Job &job) = 0;

protected:
  ~Access() = default;
};

// The receive-only UART (see the file comment).
class Line
{
public:
  // Holds the transceiver in receive, then installs and configures the driver of `pins.uart` with `spec`; `step` names
  // the failed call (a failure removes the driver again).  ESP_OK when the line is open.
  esp_err_t open(const Pins &pins, const LineSpec &spec, const char *&step);

  // Removes the driver (the transceiver stays held in receive).
  void close();

  // True while the driver is installed by open().
  bool is_open() const { return open_; }

  // Drops what the driver holds (bytes and queued events), e.g. at a start or after an overflow.
  void drop_input();

  // True when no byte waits in the hardware RX FIFO or the driver ring (nothing on its way to the task).
  bool quiet() const;

  // Waits for one UART event (at most until the deadline of `a`, at most spec.event_wait_ms), hands it to the
  // analysis through `access`, then the analysis' time-out check when its deadline has passed.  `a` is read without
  // the lock (the caller is its only writer).  Does nothing but wait spec.event_wait_ms while the line is not open.
  void step(const diag_tfbus_analysis::Analyzer &a, Access &access, uint64_t t0_us);

private:
  // Ticks of the wait for the next event: up to the analysis deadline, at least kMinIdleTicks.
  TickType_t event_wait(const diag_tfbus_analysis::Analyzer &a, uint64_t t0_us) const;
  // UART_DATA: reads the reported bytes into the analysis in chunks.
  void on_data(const uart_event_t &ev, uint64_t t_us, Access &access);
  // A line error event into the analysis; an overflow drops the driver's input.
  void on_error(uart_event_type_t type, uint64_t t_us, Access &access);
  // The analysis' time-out check once its deadline has passed.
  void poll_due(const diag_tfbus_analysis::Analyzer &a, Access &access, uint64_t t0_us);

  uart_port_t port_ = UART_NUM_1;
  QueueHandle_t events_ = nullptr;
  LineSpec spec_;
  bool open_ = false;
};

} // namespace diag::tfbus_rx
