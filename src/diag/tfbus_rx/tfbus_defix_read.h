#pragma once

// Start-up read of the DE hardware fix of an RS-485 transceiver (tfbus_defix.h of lib diag_tfbus_analysis holds the
// decision): the receive-only hold of the DE pad is released, the pin becomes an input with the internal pull-up for
// the caller's settle time, its level is read, and hold_receive() drives DE low and holds it again on every path.
// Without the fix the pull-up enables the driver for the settle time (the board's own state from power-on until the
// early hold anyway); TX stays a plain GPIO, so nothing is sent.
//
// Header only (driver/gpio calls).  Threads: the product's start-up code, before its receiver task opens the line; no
// log here, the caller logs the errors of the result.

#include <driver/gpio.h>
#include <esp_err.h>
#include <esp_rom_sys.h>

#include <cstdint>

#include "tfbus_defix.h"
#include "tfbus_hold.h"

namespace diag::tfbus_rx
{

// Outcome of read_de_fix(): the read and the GPIO results of the read and of the hold restored after it.
struct DeFixRead
{
  ::diag_tfbus_analysis::DeMeasure measure = ::diag_tfbus_analysis::DeMeasure::NotChecked;
  esp_err_t read_err = ESP_OK; // first failed call of the read; measure NotChecked when not ESP_OK
  esp_err_t hold_err = ESP_OK; // result of hold_receive() after the read
};

// Reads the DE fix on `pins.de` with `settle_us` µs of the internal pull-up (the product's config constant with its
// why-comment).  NotChecked without a DE pin (kNoPin, nothing touched) or when a GPIO call failed.
inline DeFixRead read_de_fix(const Pins &pins, uint32_t settle_us)
{
  DeFixRead out;
  if (pins.de == kNoPin)
  {
    return out;
  }
  const auto pin = static_cast<gpio_num_t>(pins.de);
  gpio_config_t c = {};
  c.pin_bit_mask = 1ull << pins.de;
  c.mode = GPIO_MODE_INPUT;
  c.pull_up_en = GPIO_PULLUP_ENABLE;
  c.pull_down_en = GPIO_PULLDOWN_DISABLE;
  c.intr_type = GPIO_INTR_DISABLE;
  esp_err_t err = gpio_hold_dis(pin);
  if (err == ESP_OK)
  {
    err = gpio_config(&c);
  }
  int level = 1;
  if (err == ESP_OK)
  {
    esp_rom_delay_us(settle_us);
    level = gpio_get_level(pin);
  }
  out.hold_err = hold_receive(pins);
  out.read_err = err;
  if (err == ESP_OK)
  {
    out.measure = level == 0 ? ::diag_tfbus_analysis::DeMeasure::Low : ::diag_tfbus_analysis::DeMeasure::High;
  }
  return out;
}

} // namespace diag::tfbus_rx
